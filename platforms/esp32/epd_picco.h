#pragma once

// E-ink driver for the Boox Picco (3.97", 800x480). Selected by board.h
// (BOARD_DISPLAY_PICCO).
//
// Picco units ship with one of four panels, told apart at boot the way the
// stock firmware does it:
//   - reset, then command 0x2E (user ID): 10 bytes, read back on the data
//     line by bit-banging. The ID names one of three SSD1677 panels:
//       YRD0426   CA FE 00 16 77 02 10 01 00 91, or 00 AF 00 01 AA 09 12 20 69 00
//       DEPG0397  any other ID starting CA FE 00 16 77
//       OPM040B3  "W040B3"
//   - none of those: command 0x70; 07 01 01 is an SSD2677 with the
//     SE0400NQW47 panel. (Anything else is driven like the YRD0426.)
//
// The SSD1677 panels use the stock init and refresh commands (the panel's own
// waveforms for YRD0426 / OPM040B3, uploaded ones for DEPG0397). The SSD2677
// takes every refresh as one stream of old+new pixel pairs and an uploaded
// waveform table. Both drivers keep their own copy of what is on the glass:
// the panels need it for page turns, and the "Converting..." box redraws the
// whole frame with the box laid over that copy.
//
// Black & white only (no grayscale pass): pictures are dithered.
//
// The IDs, init tables, refresh sequences and waveforms are ported from the
// FreeInk SDK (MIT), which recovered them from the Picco's stock firmware;
// see THIRD_PARTY.md. Not yet tested with Sami.

#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "board.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "epd_picco_luts.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "microreader/display/DrawBuffer.h"

namespace picco {

enum class Panel : uint8_t { YRD0426, DEPG0397, OPM040B3, SE0400NQW47, Unknown };

inline const char* panel_name(Panel p) {
  switch (p) {
    case Panel::YRD0426:
      return "YRD0426";
    case Panel::DEPG0397:
      return "DEPG0397";
    case Panel::OPM040B3:
      return "OPM040B3";
    case Panel::SE0400NQW47:
      return "SE0400NQW47";
    default:
      return "unknown";
  }
}

inline void delay_ms(uint32_t ms) {
  vTaskDelay(pdMS_TO_TICKS(ms));
}
inline uint32_t millis() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

// Reset the controller, send `cmd`, and read `n` bytes back on the data line
// (half duplex, bit-banged at about 100 kHz), before the SPI peripheral owns
// the pins. The stock firmware's reset timing.
inline void read_id(uint8_t cmd, uint8_t* out, uint8_t n, uint32_t rst_low_ms, uint32_t settle_ms) {
  const gpio_num_t sclk = board::kEpdSclk, mosi = board::kEpdMosi, cs = board::kEpdCs, dc = board::kEpdDc,
                   rst = board::kEpdRst, busy = board::kEpdBusy;
  // The deep-sleep path holds RESET; a held pad ignores writes.
  for (gpio_num_t p : {cs, dc, sclk, mosi, rst, busy})
    gpio_hold_dis(p);
  gpio_reset_pin(sclk);
  gpio_reset_pin(mosi);
  gpio_set_direction(cs, GPIO_MODE_OUTPUT);
  gpio_set_level(cs, 1);
  gpio_set_direction(dc, GPIO_MODE_OUTPUT);
  gpio_set_level(dc, 1);
  gpio_set_direction(sclk, GPIO_MODE_OUTPUT);
  gpio_set_level(sclk, 0);
  gpio_set_direction(mosi, GPIO_MODE_OUTPUT);
  gpio_set_direction(busy, GPIO_MODE_INPUT);
  gpio_set_pull_mode(busy, GPIO_PULLUP_ONLY);
  gpio_set_direction(rst, GPIO_MODE_OUTPUT);
  gpio_set_level(rst, 0);
  delay_ms(rst_low_ms);
  gpio_set_level(rst, 1);
  delay_ms(settle_ms);

  auto pulse = [&] {
    gpio_set_level(sclk, 1);
    esp_rom_delay_us(5);
    gpio_set_level(sclk, 0);
    esp_rom_delay_us(5);
  };
  gpio_set_level(cs, 0);
  gpio_set_level(dc, 0);
  esp_rom_delay_us(5);
  for (int bit = 0; bit < 8; ++bit, cmd = static_cast<uint8_t>(cmd << 1)) {
    gpio_set_level(mosi, (cmd & 0x80) ? 1 : 0);
    pulse();
  }
  gpio_set_direction(mosi, GPIO_MODE_INPUT);
  gpio_set_pull_mode(mosi, GPIO_PULLUP_ONLY);
  gpio_set_level(dc, 1);
  esp_rom_delay_us(5);
  for (uint8_t k = 0; k < n; ++k) {
    uint8_t b = 0;
    for (int bit = 0; bit < 8; ++bit) {
      b = static_cast<uint8_t>((b << 1) | (gpio_get_level(mosi) ? 1 : 0));
      pulse();
    }
    out[k] = b;
  }
  gpio_set_level(cs, 1);
  gpio_set_direction(mosi, GPIO_MODE_OUTPUT);
}

inline Panel classify(const uint8_t id[10]) {
  static const uint8_t yrd_a[10] = {0xCA, 0xFE, 0x00, 0x16, 0x77, 0x02, 0x10, 0x01, 0x00, 0x91};
  static const uint8_t yrd_b[10] = {0x00, 0xAF, 0x00, 0x01, 0xAA, 0x09, 0x12, 0x20, 0x69, 0x00};
  static const uint8_t opm[10] = {'W', '0', '4', '0', 'B', '3', 0, 0, 0, 0};
  if (memcmp(id, yrd_a, 10) == 0 || memcmp(id, yrd_b, 10) == 0)
    return Panel::YRD0426;
  if (memcmp(id, yrd_a, 5) == 0)
    return Panel::DEPG0397;
  if (memcmp(id, opm, 10) == 0)
    return Panel::OPM040B3;
  return Panel::Unknown;
}

inline Panel detect_panel() {
  uint8_t id[10] = {};
  read_id(0x2E, id, sizeof(id), 10, 40);
  Panel p = classify(id);
  ESP_LOGI("epd_picco", "panel ID %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X", id[0], id[1], id[2], id[3],
           id[4], id[5], id[6], id[7], id[8], id[9]);
  if (p == Panel::Unknown) {
    uint8_t rev[3] = {};
    read_id(0x70, rev, sizeof(rev), 10, 40);
    ESP_LOGI("epd_picco", "command 0x70 answers %02X %02X %02X", rev[0], rev[1], rev[2]);
    if (rev[0] == 0x07 && rev[1] == 0x01 && rev[2] == 0x01)
      p = Panel::SE0400NQW47;
  }
  ESP_LOGI("epd_picco", "panel: %s", panel_name(p));
  return p;
}

// A rectangle of new pixels laid over the frame on the glass (the
// "Converting..." box). x and w are in bytes (8 pixels).
struct Overlay {
  int x_byte = 0, y = 0, w_bytes = 0, h = 0;
  const uint8_t* buf = nullptr;
  int stride = 0;
};

// SPI plumbing shared by both controllers: manual CS and DC, like epd.h.
class SpiPanel : public microreader::IDisplay {
 public:
  static constexpr uint16_t kWidth = microreader::DisplayFrame::kPanelWidth;      // 800
  static constexpr uint16_t kHeight = microreader::DisplayFrame::kPhysicalHeight;  // 480
  static constexpr uint16_t kStride = microreader::DisplayFrame::kStride;          // 100
  static constexpr uint32_t kFrameBytes = static_cast<uint32_t>(kStride) * kHeight;
  static_assert(kWidth == 800 && kHeight == 480, "the Picco uses the X4's frame geometry");

  // B&W only: the reader skips anti-aliased text and pictures are dithered.
  bool uc_grayscale() const override {
    return true;
  }
  bool can_show_gray() const override {
    return false;
  }

 protected:
  static constexpr const char* kTag = "epd_picco";
  spi_device_handle_t spi_ = nullptr;
  uint8_t* old_ = nullptr;   // what is on the glass (kFrameBytes), or nullptr
  bool asleep_ = false;
  uint32_t last_region_ms_ = 0;

  void spi_begin_() {
    gpio_config_t out_cfg{};
    out_cfg.pin_bit_mask = (1ULL << board::kEpdCs) | (1ULL << board::kEpdDc) | (1ULL << board::kEpdRst);
    out_cfg.mode = GPIO_MODE_OUTPUT;
    gpio_config(&out_cfg);
    gpio_config_t in_cfg{};
    in_cfg.pin_bit_mask = (1ULL << board::kEpdBusy);
    in_cfg.mode = GPIO_MODE_INPUT;
    in_cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&in_cfg);
    gpio_set_level(board::kEpdCs, 1);
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdRst, 1);

    spi_bus_config_t bus{};
    bus.mosi_io_num = board::kEpdMosi;
    bus.miso_io_num = -1;
    bus.sclk_io_num = board::kEpdSclk;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    spi_bus_initialize(board::kEpdSpiHost, &bus, SPI_DMA_CH_AUTO);
    spi_device_interface_config_t dev{};
    dev.clock_speed_hz = board::kEpdSpiHz;
    dev.mode = 0;
    dev.spics_io_num = -1;
    dev.queue_size = 1;
    spi_bus_add_device(board::kEpdSpiHost, &dev, &spi_);

    old_ = static_cast<uint8_t*>(malloc(kFrameBytes));
    if (old_)
      memset(old_, 0xFF, kFrameBytes);
    else
      ESP_LOGE(kTag, "no memory for the on-glass frame copy");
  }

  void write_(const uint8_t* data, size_t len) {
    while (len > 0) {
      const size_t n = len > 4000 ? 4000 : len;
      spi_transaction_t t{};
      t.length = n * 8;
      t.tx_buffer = data;
      spi_device_polling_transmit(spi_, &t);
      data += n;
      len -= n;
    }
  }

  void command_(uint8_t cmd) {
    gpio_set_level(board::kEpdDc, 0);
    gpio_set_level(board::kEpdCs, 0);
    write_(&cmd, 1);
    gpio_set_level(board::kEpdCs, 1);
    gpio_set_level(board::kEpdDc, 1);
  }

  void data_(const uint8_t* bytes, size_t len) {
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    write_(bytes, len);
    gpio_set_level(board::kEpdCs, 1);
  }

  void command_data_(uint8_t cmd, std::initializer_list<uint8_t> bytes) {
    command_(cmd);
    for (uint8_t b : bytes)
      data_(&b, 1);
  }

  void reset_() {
    gpio_hold_dis(board::kEpdRst);
    gpio_set_level(board::kEpdRst, 1);
    delay_ms(10);
    gpio_set_level(board::kEpdRst, 0);
    delay_ms(10);
    gpio_set_level(board::kEpdRst, 1);
    delay_ms(10);
  }

  // One row of the frame to send: `frame` (or `base` with `ov` laid over it).
  static const uint8_t* row_(const uint8_t* frame, const uint8_t* base, const Overlay* ov, int y, uint8_t* tmp) {
    if (frame)
      return frame + static_cast<uint32_t>(y) * kStride;
    const uint8_t* src = base + static_cast<uint32_t>(y) * kStride;
    if (!ov || y < ov->y || y >= ov->y + ov->h)
      return src;
    memcpy(tmp, src, kStride);
    memcpy(tmp + ov->x_byte, ov->buf + static_cast<uint32_t>(y - ov->y) * ov->stride, ov->w_bytes);
    return tmp;
  }

  // Lay the overlay into the on-glass copy once it is shown.
  void apply_overlay_(const Overlay& ov) {
    if (!old_)
      return;
    for (int r = 0; r < ov.h; ++r)
      memcpy(old_ + static_cast<uint32_t>(ov.y + r) * kStride + ov.x_byte,
             ov.buf + static_cast<uint32_t>(r) * ov.stride, ov.w_bytes);
  }

  // The "Converting..." box: phys_x is a panel column (a multiple of 8). The
  // whole frame is redrawn with the box laid over the copy of the glass, at
  // most once a second (the bar moves in small steps).
  bool make_overlay_(int phys_x, int phys_y, int phys_w, int phys_h, const uint8_t* buf, int stride, Overlay& ov) {
    if (!old_ || !buf || phys_x < 0 || phys_y < 0 || phys_x % 8 != 0 || phys_x + phys_w > kWidth ||
        phys_y + phys_h > kHeight || phys_w <= 0 || phys_h <= 0)
      return false;
    const uint32_t now = millis();
    if (last_region_ms_ != 0 && now - last_region_ms_ < 1000)
      return false;
    last_region_ms_ = now;
    ov.x_byte = phys_x / 8;
    ov.y = phys_y;
    ov.w_bytes = (phys_w + 7) / 8;
    ov.h = phys_h;
    ov.buf = buf;
    ov.stride = stride;
    return true;
  }
};

// ---------------------------------------------------------------------------
// SSD1677 panels: YRD0426, DEPG0397, OPM040B3. BUSY is HIGH while working.
// ---------------------------------------------------------------------------
class Ssd1677Picco final : public SpiPanel {
 public:
  void begin(Panel p) {
    depg_ = (p == Panel::DEPG0397);
    opm_ = (p == Panel::OPM040B3);
    spi_begin_();
    reset_();
    init_controller_();
    ESP_LOGI(kTag, "SSD1677 (%s) ready", panel_name(p));
  }

  void full_refresh(const uint8_t* pixels, microreader::RefreshMode mode, bool turnOffScreen) override {
    display_(pixels, nullptr, mode == microreader::RefreshMode::Half ? Mode::Half : Mode::Full, turnOffScreen);
  }

  void partial_refresh(const uint8_t* new_pixels, const uint8_t* /*prev_pixels*/) override {
    display_(new_pixels, nullptr, Mode::Fast, true);
  }

  void partial_refresh_region(int phys_x, int phys_y, int phys_w, int phys_h, const uint8_t* buf,
                              int stride) override {
    Overlay ov;
    if (make_overlay_(phys_x, phys_y, phys_w, phys_h, buf, stride, ov))
      display_(nullptr, &ov, Mode::Fast, true);
  }

  bool is_busy() const override {
    return gpio_get_level(board::kEpdBusy) == 1;
  }

  void deep_sleep() override {
    wait_busy_("pre-sleep");
    power_off_();
    command_data_(0x10, {0x01});  // deep sleep (the stock firmware's mode 1)
    asleep_ = true;
  }

 private:
  enum class Mode : uint8_t { Full, Half, Fast };
  bool depg_ = false;
  bool opm_ = false;
  bool screen_on_ = false;
  bool need_full_ = true;  // the first refresh after init cleans the glass

  void wait_busy_(const char* what, uint32_t timeout_ms = 30000) {
    const uint32_t start = millis();
    while (gpio_get_level(board::kEpdBusy) == 1) {
      delay_ms(1);
      if (millis() - start > timeout_ms) {
        ESP_LOGE(kTag, "BUSY stuck: %s", what);
        need_full_ = true;
        return;
      }
    }
  }

  // After 0x20: give BUSY a moment to rise, then wait for the refresh.
  void wait_refresh_(const char* what) {
    const uint32_t t0 = millis();
    while (gpio_get_level(board::kEpdBusy) == 0 && millis() - t0 < 20)
      esp_rom_delay_us(200);
    wait_busy_(what);
  }

  void init_controller_() {
    command_(0x12);  // soft reset
    delay_ms(10);
    wait_busy_("soft reset");
    if (opm_) {
      command_data_(0x01, {0xDF, 0x01, 0x02});
      command_data_(0x11, {0x00});
      command_data_(0x44, {0x1F, 0x03, 0x00, 0x00});
      command_data_(0x45, {0xDF, 0x01, 0x00, 0x00});
      command_data_(0x18, {0x80});
      command_data_(0x0C, {0xAE, 0xC7, 0xC3, 0xC0, 0x80});
      command_data_(0x22, {0xF7});
      command_data_(0x3C, {0x03});
      command_data_(0x46, {0xE7});
    } else {
      command_data_(0x01, {0x01, 0x8F, 0x02});
      command_data_(0x11, {0x01});
      command_data_(0x44, {0x00, 0x00, 0x03, 0x1F});
      command_data_(0x45, {0x01, 0x8F, 0x00, 0x00});
      command_data_(0x4E, {0x00, 0x00});
      command_data_(0x4F, {0x01, 0x8F});
      command_data_(0x3C, {0x01});
      command_data_(0x21, {0x00, 0x00});
      command_data_(0x0C, {0xAE, 0xC7, 0xC3, 0xC0, 0x80});
      command_data_(0x18, {0x80});
    }
    screen_on_ = false;
    asleep_ = false;
    need_full_ = !opm_;
    if (opm_) {
      // The OPM panel paints itself white at start-up, as the stock firmware does.
      wait_busy_("OPM auto fill");
      set_ram_area_();
      fill_plane_(0x24, 0xFF);
      command_(0x20);
      wait_refresh_("OPM initial white");
      command_data_(0x3C, {0x80});
      if (old_)
        memset(old_, 0xFF, kFrameBytes);
    }
  }

  void wake_if_needed_() {
    if (!asleep_)
      return;
    reset_();
    init_controller_();
  }

  // The whole panel; the gate lines run bottom-up (as on the X4).
  void set_ram_area_() {
    command_data_(0x11, {0x01});  // X increments, Y decrements
    command_data_(0x44, {0x00, 0x00, static_cast<uint8_t>((kWidth - 1) % 256), static_cast<uint8_t>((kWidth - 1) / 256)});
    command_data_(0x45, {static_cast<uint8_t>((kHeight - 1) % 256), static_cast<uint8_t>((kHeight - 1) / 256), 0x00,
                         0x00});
    command_data_(0x4E, {0x00, 0x00});
    command_data_(0x4F, {static_cast<uint8_t>((kHeight - 1) % 256), static_cast<uint8_t>((kHeight - 1) / 256)});
  }

  void fill_plane_(uint8_t cmd, uint8_t value) {
    uint8_t chunk[1000];
    memset(chunk, value, sizeof(chunk));
    command_(cmd);
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    for (uint32_t sent = 0; sent < kFrameBytes; sent += sizeof(chunk))
      write_(chunk, sizeof(chunk));
    gpio_set_level(board::kEpdCs, 1);
  }

  // One RAM plane: `frame`, or the copy of the glass with `ov` laid over it.
  void plane_(uint8_t cmd, const uint8_t* frame, const Overlay* ov) {
    command_(cmd);
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    if (frame) {
      write_(frame, kFrameBytes);
    } else {
      uint8_t tmp[kStride];
      for (int y = 0; y < kHeight; ++y)
        write_(row_(nullptr, old_, ov, y, tmp), kStride);
    }
    gpio_set_level(board::kEpdCs, 1);
  }

  // Upload a 110-byte board waveform (DEPG0397).
  void load_lut_(const uint8_t* lut) {
    command_(0x32);
    data_(lut, 105);
    command_data_(0x03, {lut[105]});
    command_data_(0x04, {lut[106], lut[107], lut[108]});
    command_data_(0x2C, {lut[109]});
  }

  void display_(const uint8_t* frame, const Overlay* ov, Mode mode, bool turn_off) {
    if (!frame && !ov)
      return;
    wake_if_needed_();
    wait_busy_("pre-refresh");
    if (need_full_)
      mode = Mode::Full;
    else if (!old_ && mode == Mode::Fast)
      mode = Mode::Half;  // no copy of the glass: drive every pixel
    const uint32_t t0 = millis();

    set_ram_area_();
    plane_(0x24, frame, ov);  // new frame
    set_ram_area_();
    if (mode == Mode::Fast)
      plane_(0x26, old_, nullptr);  // what is on the glass, for a page turn
    else
      plane_(0x26, frame, ov);

    // Refresh, in the stock firmware's order. Full: the panel's full
    // waveform (0xF7); Half: its single-pass clean (0xD7 at a set
    // temperature); Fast: the reader waveform (0xDF). DEPG0397 swaps in
    // its own waveforms and so skips the OTP load (bit 0x10).
    command_data_(0x21, {static_cast<uint8_t>(mode == Mode::Fast ? 0x00 : 0x40)});
    const uint8_t* lut = depg_ ? (mode == Mode::Fast ? kLutDepgFast : kLutDepgFull) : nullptr;
    if (lut)
      load_lut_(lut);
    uint8_t ctrl2 = mode == Mode::Fast ? 0xDF : mode == Mode::Half ? 0xD7 : 0xF7;
    if (lut)
      ctrl2 &= static_cast<uint8_t>(~0x10);
    if (mode == Mode::Half)
      command_data_(0x1A, {0x5A});
    if (!turn_off)
      ctrl2 &= 0xFC;  // keep the panel powered
    if (screen_on_)
      ctrl2 &= 0x3F;  // already powered
    command_data_(0x22, {ctrl2});
    command_(0x20);
    wait_refresh_("refresh");
    screen_on_ = (ctrl2 & 0x03) == 0;

    if (old_) {
      if (frame)
        memcpy(old_, frame, kFrameBytes);
      else
        apply_overlay_(*ov);
    }
    need_full_ = false;
    ESP_LOGI(kTag, "refresh %s took %lums", mode == Mode::Fast ? "FAST" : mode == Mode::Half ? "HALF" : "FULL",
             static_cast<unsigned long>(millis() - t0));
  }

  void power_off_() {
    if (!screen_on_)
      return;
    command_data_(0x3C, {static_cast<uint8_t>(opm_ ? 0x03 : 0x01)});  // park the border
    command_data_(0x22, {0x03});
    command_(0x20);
    delay_ms(1);
    wait_busy_("power off");
    screen_on_ = false;
  }
};

// ---------------------------------------------------------------------------
// SSD2677 with the SE0400NQW47 panel. BUSY is LOW while working. Every
// refresh streams old+new pixel pairs and uploads its waveform.
// ---------------------------------------------------------------------------
class Ssd2677Picco final : public SpiPanel {
 public:
  void begin() {
    spi_begin_();
    init_panel_();
    ESP_LOGI(kTag, "SSD2677 (SE0400NQW47) ready");
  }

  void full_refresh(const uint8_t* pixels, microreader::RefreshMode /*mode*/, bool /*turnOffScreen*/) override {
    display_(pixels, nullptr, false);
  }

  void partial_refresh(const uint8_t* new_pixels, const uint8_t* /*prev_pixels*/) override {
    display_(new_pixels, nullptr, true);
  }

  void partial_refresh_region(int phys_x, int phys_y, int phys_w, int phys_h, const uint8_t* buf,
                              int stride) override {
    Overlay ov;
    if (make_overlay_(phys_x, phys_y, phys_w, phys_h, buf, stride, ov))
      display_(nullptr, &ov, true);
  }

  bool is_busy() const override {
    return gpio_get_level(board::kEpdBusy) == 0;
  }

  void deep_sleep() override {
    wait_busy_("pre-sleep");
    power_off_();
    command_data_(0x07, {0xA5});
    asleep_ = true;
    need_full_ = true;
  }

 private:
  static constexpr uint16_t kLutLen = 535;
  bool needs_power_on_ = true;
  bool need_full_ = true;      // the first refresh after init uses the full waveform
  bool glass_unknown_ = true;  // nothing drawn yet since power-up

  void wait_busy_(const char* what, uint32_t timeout_ms = 30000) {
    const uint32_t start = millis();
    while (gpio_get_level(board::kEpdBusy) == 0) {
      delay_ms(1);
      if (millis() - start > timeout_ms) {
        ESP_LOGE(kTag, "BUSY stuck: %s", what);
        need_full_ = true;
        return;
      }
    }
  }

  // After a command that starts work: give BUSY up to 100 ms to drop.
  void wait_work_(const char* what) {
    const uint32_t t0 = millis();
    while (gpio_get_level(board::kEpdBusy) == 1 && millis() - t0 < 100)
      delay_ms(1);
    wait_busy_(what);
  }

  void init_panel_() {
    reset_();
    wait_busy_("reset");
    struct Cmd {
      uint8_t cmd, len, delay;
      uint8_t data[9];
    };
    static const Cmd kInit[] = {
        {0x00, 2, 10, {0x27, 0x09}},
        {0x83, 9, 0, {0x00, 0x00, 0x03, 0x1F, 0x00, 0xC8, 0x02, 0xA8, 0x01}},
        {0x01, 6, 0, {0x07, 0xF0, 0x22, 0x20, 0x78, 0x22}},
        {0x06, 4, 0, {0x0F, 0x8B, 0x93, 0xC1}},
        {0xE7, 1, 0, {0xC1}},
        {0x50, 1, 0, {0x77}},
        {0x62, 8, 0, {0x98, 0x98, 0x98, 0x75, 0xCA, 0xB2, 0x98, 0x7E}},
        {0xE0, 1, 0, {0x10}},
        {0x65, 4, 0, {0x00, 0x00, 0x00, 0x00}},
        {0x30, 1, 0, {0x04}},
        {0x82, 1, 0, {0x28}},
        {0xE9, 1, 0, {0x01}},
    };
    for (const Cmd& c : kInit) {
      command_(c.cmd);
      data_(c.data, c.len);
      if (c.delay)
        delay_ms(c.delay);
    }
    wait_busy_("init");
    needs_power_on_ = true;
    asleep_ = false;
  }

  void wake_if_needed_() {
    if (!asleep_)
      return;
    init_panel_();
  }

  // 8 old + 8 new pixels -> two bytes of 2-bit pairs (old in the high bit).
  static void pack_(uint8_t old_byte, uint8_t new_byte, uint8_t* out) {
    static constexpr uint8_t spread[] = {0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15,
                                         0x40, 0x41, 0x44, 0x45, 0x50, 0x51, 0x54, 0x55};
    out[0] = static_cast<uint8_t>((spread[old_byte >> 4] << 1) | spread[new_byte >> 4]);
    out[1] = static_cast<uint8_t>((spread[old_byte & 15] << 1) | spread[new_byte & 15]);
  }

  // Stream old+new for the whole panel. A null `old` is all white; a null
  // `frame` is the copy of the glass with `ov` laid over it. `old_fill`
  // replaces `old` with a constant byte.
  void send_pairs_(const uint8_t* old, const uint8_t* frame, const Overlay* ov, int old_fill = -1,
                   int new_fill = -1) {
    command_(0x10);
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    uint8_t out[kStride * 2 * 5];  // five rows at a time
    uint8_t tmp[kStride];
    size_t n = 0;
    for (int y = 0; y < kHeight; ++y) {
      const uint8_t* o = old ? old + static_cast<uint32_t>(y) * kStride : nullptr;
      const uint8_t* f = (frame || ov) ? row_(frame, old_, ov, y, tmp) : nullptr;
      for (int xb = 0; xb < kStride; ++xb) {
        const uint8_t ob = old_fill >= 0 ? static_cast<uint8_t>(old_fill) : o ? o[xb] : 0xFF;
        const uint8_t nb = new_fill >= 0 ? static_cast<uint8_t>(new_fill) : f ? f[xb] : 0xFF;
        pack_(ob, nb, &out[n]);
        n += 2;
      }
      if (n == sizeof(out)) {
        write_(out, n);
        n = 0;
      }
    }
    if (n)
      write_(out, n);
    gpio_set_level(board::kEpdCs, 1);
  }

  void power_on_() {
    if (!needs_power_on_)
      return;
    command_(0x04);
    wait_work_("power on");
    needs_power_on_ = false;
  }

  void power_off_() {
    if (needs_power_on_)
      return;
    command_data_(0x02, {0x00});
    wait_work_("power off");
    needs_power_on_ = true;
  }

  void refresh_with_(const uint8_t* lut) {
    command_(0x20);
    data_(lut, kLutLen);
    power_on_();
    command_data_(0x12, {0x00});
    wait_work_("refresh");
    power_off_();
  }

  void display_(const uint8_t* frame, const Overlay* ov, bool fast) {
    if (!frame && !ov)
      return;
    wake_if_needed_();
    wait_busy_("pre-refresh");
    const uint32_t t0 = millis();
    if (glass_unknown_ || !old_) {
      // Whatever was on the glass before (the stock firmware's last screen):
      // drive every pixel black-to-white first, then paint from white.
      send_pairs_(nullptr, nullptr, nullptr, 0x00, 0xFF);
      refresh_with_(kLutSe0400Full);
      if (old_)
        memset(old_, 0xFF, kFrameBytes);
      glass_unknown_ = false;
      fast = false;
    }
    if (need_full_)
      fast = false;
    send_pairs_(old_, frame, ov);
    refresh_with_(fast ? kLutSe0400Fast : kLutSe0400Full);
    if (old_) {
      if (frame)
        memcpy(old_, frame, kFrameBytes);
      else
        apply_overlay_(*ov);
    }
    need_full_ = false;
    ESP_LOGI(kTag, "refresh %s took %lums", fast ? "FAST" : "FULL", static_cast<unsigned long>(millis() - t0));
  }
};

}  // namespace picco

// The Picco's display, whichever panel this unit has.
class EInkDisplay final : public microreader::IDisplay {
 public:
  void begin() {
    panel_ = picco::detect_panel();
    if (panel_ == picco::Panel::SE0400NQW47) {
      ssd2677_.begin();
      active_ = &ssd2677_;
    } else {
      ssd1677_.begin(panel_ == picco::Panel::Unknown ? picco::Panel::YRD0426 : panel_);
      active_ = &ssd1677_;
    }
  }

  picco::Panel panel() const {
    return panel_;
  }

  // Serial-upload LUTs are in the X4's SSD1677 format; not used here.
  void set_grayscale_lut(const uint8_t*) {}
  void set_grayscale_revert_lut(const uint8_t*) {}

  void full_refresh(const uint8_t* pixels, microreader::RefreshMode mode, bool turnOffScreen) override {
    active_->full_refresh(pixels, mode, turnOffScreen);
  }
  void partial_refresh(const uint8_t* new_pixels, const uint8_t* prev_pixels) override {
    active_->partial_refresh(new_pixels, prev_pixels);
  }
  void partial_refresh_region(int x, int y, int w, int h, const uint8_t* buf, int stride) override {
    active_->partial_refresh_region(x, y, w, h, buf, stride);
  }
  void deep_sleep() override {
    active_->deep_sleep();
  }
  bool is_busy() const override {
    return active_->is_busy();
  }
  bool uc_grayscale() const override {
    return true;
  }
  bool can_show_gray() const override {
    return false;
  }

 private:
  picco::Panel panel_ = picco::Panel::Unknown;
  picco::Ssd1677Picco ssd1677_;
  picco::Ssd2677Picco ssd2677_;
  microreader::IDisplay* active_ = &ssd1677_;
};
