#pragma once

// E-ink driver for the Xteink X4 Classic and X4 Pro (800x480). Selected by
// board.h (BOARD_DISPLAY_XTEINK_S3).
//
// Both readers ship with one of three display controllers on the same glass
// and the same pins:
//   - SSD1677, the X4's controller: epd.h drives it, with the X4's grayscale
//   - UC8179 and UC8279 ("UltraChip" parts): UcPanel800 below, black & white
//     only (no grayscale tint pass yet; see can_show_gray())
//
// begin() finds out which one it is by asking the controller over the data
// line (bit-banged, before the SPI peripheral takes the pins):
//   - X4 Classic, the way its stock firmware does: reset, send the version
//     command (0x70), read three bytes. Byte 2 names the UltraChip panel.
//     When it isn't one of those, the factory setting "screenType" in NVS
//     (namespace hw_calib) decides: UltraChip values mean UC8179/UC8279,
//     anything else SSD1677, and with no setting the stock firmware assumes
//     UC8279.
//   - X4 Pro: two passes that each read the status (0x71) and five version
//     bytes; an UltraChip part answers with a real status and a version both
//     passes agree on (or the 00 00 <panel ID> Xteink documents). Its panel ID
//     picks UC8279, anything else UC8179. No answer: SSD1677.
//
// The probes, the panel IDs, and the UC8179/UC8279 command sequences (init,
// full and differential refresh, the 800x600 addressing with 120 hidden gate
// lines, deep sleep) are ported from the FreeInk SDK (MIT), whose X4 Classic
// and X4 Pro support was recovered from the stock firmware and tested on
// hardware there; see THIRD_PARTY.md. Not yet tested with Sami.

#include <cstring>
#include <initializer_list>

#include "board.h"
#include "epd.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "microreader/display/DrawBuffer.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace xteink_s3 {

enum class Controller : uint8_t { SSD1677, UC8179, UC8279 };

inline const char* controller_name(Controller c) {
  return c == Controller::UC8179 ? "UC8179" : c == Controller::UC8279 ? "UC8279" : "SSD1677";
}

inline void delay_ms(uint32_t ms) {
  vTaskDelay(pdMS_TO_TICKS(ms));
}
inline uint32_t millis() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

// Read the panel's version bytes by bit-banging, before the SPI peripheral
// owns the pins. Returns byte 2 (the panel ID); `ver` gets all three.
inline uint8_t read_panel_id(uint8_t ver[3]) {
  const gpio_num_t sclk = board::kEpdSclk, mosi = board::kEpdMosi, cs = board::kEpdCs, dc = board::kEpdDc,
                   rst = board::kEpdRst, busy = board::kEpdBusy;
  gpio_reset_pin(sclk);
  gpio_reset_pin(mosi);
  gpio_set_direction(cs, GPIO_MODE_OUTPUT);
  gpio_set_level(cs, 1);
  gpio_set_direction(sclk, GPIO_MODE_OUTPUT);
  gpio_set_level(sclk, 0);
  gpio_set_direction(dc, GPIO_MODE_OUTPUT);
  gpio_set_level(dc, 1);
  gpio_set_direction(mosi, GPIO_MODE_OUTPUT);
  gpio_set_direction(busy, GPIO_MODE_INPUT);

  gpio_set_direction(rst, GPIO_MODE_OUTPUT);
  gpio_set_level(rst, 1);
  delay_ms(10);
  gpio_set_level(rst, 0);
  delay_ms(50);
  gpio_set_level(rst, 1);
  delay_ms(50);
  // An UltraChip part reports idle with BUSY HIGH; give it up to 300 ms.
  const uint32_t start = millis();
  while (gpio_get_level(busy) == 0 && millis() - start < 300)
    delay_ms(1);

  gpio_set_level(cs, 0);
  gpio_set_level(dc, 0);
  uint8_t cmd = 0x70;
  for (int bit = 0; bit < 8; ++bit) {
    gpio_set_level(mosi, (cmd & 0x80) ? 1 : 0);
    esp_rom_delay_us(1);
    gpio_set_level(sclk, 1);
    esp_rom_delay_us(1);
    gpio_set_level(sclk, 0);
    cmd = static_cast<uint8_t>(cmd << 1);
  }
  gpio_set_level(dc, 1);
  esp_rom_delay_us(1);
  gpio_set_direction(mosi, GPIO_MODE_INPUT);  // the stock firmware uses no pull-up here
  esp_rom_delay_us(2);
  for (int i = 0; i < 3; ++i) {
    uint8_t b = 0;
    for (int bit = 0; bit < 8; ++bit) {
      gpio_set_level(sclk, 0);
      esp_rom_delay_us(1);
      gpio_set_level(sclk, 1);
      esp_rom_delay_us(1);
      b = static_cast<uint8_t>((b << 1) | (gpio_get_level(mosi) ? 1 : 0));
    }
    gpio_set_level(sclk, 0);
    esp_rom_delay_us(1);
    ver[i] = b;
  }
  gpio_set_level(cs, 1);
  gpio_set_direction(mosi, GPIO_MODE_OUTPUT);
  return ver[2];
}

// The factory's record of the panel (NVS hw_calib/screenType), if any.
inline bool read_screen_type(uint8_t& out) {
  // Never erase NVS here: it holds the factory calibration.
  const esp_err_t init = nvs_flash_init();
  if (init != ESP_OK && init != ESP_ERR_NVS_NO_FREE_PAGES && init != ESP_ERR_NVS_NEW_VERSION_FOUND)
    return false;
  nvs_handle_t h;
  if (nvs_open("hw_calib", NVS_READONLY, &h) != ESP_OK)
    return false;
  const esp_err_t err = nvs_get_u8(h, "screenType", &out);
  nvs_close(h);
  return err == ESP_OK;
}

inline bool id_is_uc8179(uint8_t id) {
  return id == 0x01 || id == 0x40;
}
inline bool id_is_uc8279(uint8_t id) {
  return id == 0x02 || id == 0x03 || id == 0x41 || id == 0x42 || id == 0x67 || id == 0x68 || id == 0x69;
}

// ---- X4 Pro: two-pass status + version probe ----

inline void clock_delay_() {
  esp_rom_delay_us(1);
}

inline void write_byte_(uint8_t b) {
  for (int i = 0; i < 8; ++i) {
    gpio_set_level(board::kEpdMosi, (b & 0x80) ? 1 : 0);
    clock_delay_();
    gpio_set_level(board::kEpdSclk, 1);
    clock_delay_();
    gpio_set_level(board::kEpdSclk, 0);
    b = static_cast<uint8_t>(b << 1);
  }
}

// Command, then `len` bytes read back on the (bidirectional) data line.
inline void command_read_(uint8_t cmd, uint8_t* out, size_t len) {
  gpio_set_direction(board::kEpdMosi, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kEpdDc, 0);
  gpio_set_level(board::kEpdCs, 0);
  clock_delay_();
  write_byte_(cmd);
  gpio_set_level(board::kEpdDc, 1);
  gpio_set_direction(board::kEpdMosi, GPIO_MODE_INPUT);
  gpio_set_pull_mode(board::kEpdMosi, GPIO_PULLUP_ONLY);
  clock_delay_();
  for (size_t i = 0; i < len; ++i) {
    uint8_t b = 0;
    for (int bit = 0; bit < 8; ++bit) {
      // The controller shifts the next bit out on the falling edge: sample
      // while the clock is low, then pulse.
      clock_delay_();
      b = static_cast<uint8_t>((b << 1) | (gpio_get_level(board::kEpdMosi) ? 1 : 0));
      gpio_set_level(board::kEpdSclk, 1);
      clock_delay_();
      gpio_set_level(board::kEpdSclk, 0);
    }
    out[i] = b;
  }
  gpio_set_level(board::kEpdCs, 1);
  gpio_set_pull_mode(board::kEpdMosi, GPIO_FLOATING);
  gpio_set_direction(board::kEpdMosi, GPIO_MODE_OUTPUT);
}

inline bool ver_is_floating_(const uint8_t ver[5]) {
  for (int i = 1; i < 5; ++i)
    if (ver[i] != ver[0])
      return false;
  return true;  // all five the same: nothing is driving the line
}

inline bool ver_is_stock_id_(const uint8_t ver[5]) {
  return ver[0] == 0x00 && ver[1] == 0x00 && (id_is_uc8179(ver[2]) || id_is_uc8279(ver[2]));
}

inline bool flg_driven_(uint8_t flg) {
  return flg != 0x00 && flg != 0xFF && (flg & 0x01);  // a real status with BUSY_N (idle) set
}

// One pass: reset, then read the status and version registers.
inline bool probe_pass_(uint8_t ver[5], uint8_t* flg_out, uint32_t rst_low_ms) {
  gpio_set_direction(board::kEpdCs, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kEpdCs, 1);
  gpio_set_direction(board::kEpdSclk, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kEpdSclk, 0);
  gpio_set_direction(board::kEpdDc, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kEpdDc, 0);
  gpio_set_direction(board::kEpdMosi, GPIO_MODE_OUTPUT);
  gpio_set_direction(board::kEpdBusy, GPIO_MODE_INPUT);
  gpio_set_direction(board::kEpdRst, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kEpdRst, 1);
  delay_ms(2);
  gpio_set_level(board::kEpdRst, 0);
  delay_ms(rst_low_ms);
  gpio_set_level(board::kEpdRst, 1);
  delay_ms(30);
  uint8_t flg = 0;
  command_read_(0x71, &flg, 1);
  command_read_(0x70, ver, 5);
  if (flg_out)
    *flg_out = flg;
  return flg_driven_(flg) && !ver_is_floating_(ver);
}

// True for an UltraChip controller; `ver` gets the version bytes.
inline bool probe_two_pass(uint8_t ver[5]) {
  gpio_reset_pin(board::kEpdSclk);
  gpio_reset_pin(board::kEpdMosi);
  uint8_t ver1[5] = {}, ver2[5] = {}, flg1 = 0;
  const bool pass1 = probe_pass_(ver1, &flg1, 1);
  delay_ms(2);
  // The vendor's reset timing (50 ms low) on the confirming pass.
  const bool pass2 = probe_pass_(ver2, nullptr, (pass1 || ver_is_stock_id_(ver1)) ? 50 : 1);
  const bool agree = memcmp(ver1, ver2, 5) == 0;
  bool confirmed = pass1 && pass2 && agree;
  const bool stock_id = !confirmed && agree && ver_is_stock_id_(ver1);
  confirmed = confirmed || stock_id;
  memcpy(ver, (pass1 && pass2) || stock_id ? ver2 : ver1, 5);

  // Some UltraChip modules read the version as all FF but still answer the
  // status and their MTP memory: a programmed MTP starts with A5, a blank one
  // reads back the same twice (a floating line can't).
  if (!confirmed && flg_driven_(flg1) && agree && ver_is_floating_(ver1) && ver1[0] == 0xFF) {
    uint8_t mtp1[49] = {}, mtp2[49] = {};
    command_read_(0xA2, mtp1, sizeof(mtp1));  // one dummy byte, then MTP
    bool uniform = true;
    for (size_t i = 2; i < sizeof(mtp1); ++i)
      uniform = uniform && mtp1[i] == mtp1[1];
    if (mtp1[1] == 0xA5) {
      confirmed = true;
    } else if (!uniform) {
      command_read_(0xA2, mtp2, sizeof(mtp2));
      confirmed = memcmp(mtp1 + 1, mtp2 + 1, sizeof(mtp1) - 1) == 0;
    }
  }

  // Leave the pins released.
  gpio_set_direction(board::kEpdSclk, GPIO_MODE_INPUT);
  gpio_set_direction(board::kEpdMosi, GPIO_MODE_INPUT);
  gpio_set_direction(board::kEpdCs, GPIO_MODE_INPUT);
  gpio_set_pull_mode(board::kEpdCs, GPIO_PULLUP_ONLY);
  gpio_set_direction(board::kEpdDc, GPIO_MODE_INPUT);
  gpio_set_direction(board::kEpdRst, GPIO_MODE_INPUT);
  return confirmed;
}

inline Controller detect_controller() {
  if constexpr (board::kPanelProbeTwoPass) {
    uint8_t ver[5] = {};
    const bool uc = probe_two_pass(ver);
    const Controller c = !uc ? Controller::SSD1677 : id_is_uc8279(ver[2]) ? Controller::UC8279 : Controller::UC8179;
    ESP_LOGI("epd_s3", "panel probe %02X %02X %02X %02X %02X -> %s", ver[0], ver[1], ver[2], ver[3], ver[4],
             controller_name(c));
    return c;
  }
  uint8_t ver[3] = {};
  const uint8_t id = read_panel_id(ver);
  Controller c;
  const char* why;
  if (id_is_uc8179(id)) {
    c = Controller::UC8179;
    why = "panel ID";
  } else if (id_is_uc8279(id)) {
    c = Controller::UC8279;
    why = "panel ID";
  } else {
    uint8_t st = 0;
    if (!read_screen_type(st)) {
      c = Controller::UC8279;
      why = "no factory setting, stock default";
    } else if (st == 1 || st == 0x0B) {
      c = Controller::UC8179;
      why = "factory setting";
    } else if (st == 2 || st == 0x0C) {
      c = Controller::UC8279;
      why = "factory setting";
    } else {
      c = Controller::SSD1677;
      why = "factory setting";
    }
  }
  ESP_LOGI("epd_s3", "panel probe %02X %02X %02X -> %s (%s)", ver[0], ver[1], ver[2], controller_name(c), why);
  return c;
}

// ---------------------------------------------------------------------------
// UC8179 / UC8279 at 800x480. Both are addressed as 800x600; the panel shows
// 480 of those gate lines. Waveforms come from the panel's own OTP memory.
// Black & white only: full refresh (clean flash), "half" refresh (a scrub that
// drives every pixel), and differential page turns.
// ---------------------------------------------------------------------------
class UcPanel800 : public microreader::IDisplay {
 public:
  static constexpr uint16_t kWidth = microreader::DisplayFrame::kPanelWidth;      // 800
  static constexpr uint16_t kHeight = microreader::DisplayFrame::kPhysicalHeight;  // 480
  static constexpr uint16_t kStride = microreader::DisplayFrame::kStride;          // 100
  static constexpr uint16_t kGates = 600;
  static_assert(kWidth == 800 && kHeight == 480, "the X4 Classic and X4 Pro use the X4's frame geometry");

  void begin(Controller c) {
    is8179_ = (c == Controller::UC8179);

    gpio_config_t out_cfg{};
    out_cfg.pin_bit_mask = (1ULL << board::kEpdCs) | (1ULL << board::kEpdDc) | (1ULL << board::kEpdRst);
    out_cfg.mode = GPIO_MODE_OUTPUT;
    gpio_config(&out_cfg);
    gpio_config_t in_cfg{};
    in_cfg.pin_bit_mask = (1ULL << board::kEpdBusy);
    in_cfg.mode = GPIO_MODE_INPUT;
    gpio_config(&in_cfg);
    gpio_set_level(board::kEpdCs, 1);
    gpio_set_level(board::kEpdDc, 1);

    spi_bus_config_t bus{};
    bus.mosi_io_num = board::kEpdMosi;
    bus.miso_io_num = board::kSpiMiso;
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

    reset_();
    init_controller_();
    ESP_LOGI(kTag, "%s panel ready", is8179_ ? "UC8179" : "UC8279");
  }

  // ---- microreader::IDisplay ----

  void full_refresh(const uint8_t* pixels, microreader::RefreshMode mode, bool turnOffScreen) override {
    display_(pixels, mode == microreader::RefreshMode::Half ? Mode::Scrub : Mode::Full, turnOffScreen);
  }

  void partial_refresh(const uint8_t* new_pixels, const uint8_t* /*prev_pixels*/) override {
    display_(new_pixels, Mode::Fast, false);
  }

  // No grayscale on these controllers yet: the staging calls are ignored and
  // DrawBuffer draws pictures in black & white instead (can_show_gray()).
  void write_ram_bw(const uint8_t*) override {}
  void write_ram_red(const uint8_t*) override {}
  void grayscale_refresh(bool) override {}
  void grayscale_refresh_1pass(bool) override {}
  void revert_grayscale(const uint8_t*) override {}
  bool uc_grayscale() const override {
    return true;  // keeps the reader from attempting anti-aliased text
  }
  bool can_show_gray() const override {
    return false;
  }

  // The "Converting..." box needs sub-rectangle updates; not done yet.
  void partial_refresh_region(int, int, int, int, const uint8_t*, int) override {}

  bool is_busy() const override {
    return gpio_get_level(board::kEpdBusy) == 0;  // BUSY is LOW while working
  }

  void deep_sleep() override {
    wait_idle_("pre-sleep");
    if (screen_on_) {
      command_(0x02);  // power off
      wait_idle_("power-off");
      screen_on_ = false;
    }
    command_(0x07);  // deep sleep
    data_(0xA5);
    asleep_ = true;
    old_plane_valid_ = false;  // RAM is lost
  }

 private:
  static constexpr const char* kTag = "epd_s3";
  enum class Mode : uint8_t { Full, Scrub, Fast };

  spi_device_handle_t spi_ = nullptr;
  bool is8179_ = false;
  bool screen_on_ = false;
  bool asleep_ = false;
  bool old_plane_valid_ = false;  // 0x10 holds the frame on screen
  bool need_full_clear_ = true;   // first refresh after init is a clean flash

  // ---- SPI plumbing (manual CS/DC, like epd.h) ----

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

  void data_(uint8_t v) {
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    write_(&v, 1);
    gpio_set_level(board::kEpdCs, 1);
  }

  void command_data_(uint8_t cmd, std::initializer_list<uint8_t> bytes) {
    command_(cmd);
    for (uint8_t b : bytes)
      data_(b);
  }

  // One RAM plane, in one burst: 600 gate lines of 100 bytes. The UC8179
  // takes the visible rows bottom-up with the hidden lines after them; the
  // UC8279 takes 120 hidden lines first, then the rows top-down.
  void plane_(uint8_t cmd, const uint8_t* frame, bool invert) {
    command_(cmd);
    gpio_set_level(board::kEpdDc, 1);
    gpio_set_level(board::kEpdCs, 0);
    uint8_t row[kStride];
    memset(row, 0xFF, sizeof(row));
    const uint16_t hidden = kGates - kHeight;
    if (!is8179_)
      for (uint16_t i = 0; i < hidden; ++i)
        write_(row, kStride);
    for (uint16_t n = 0; n < kHeight; ++n) {
      const uint16_t y = is8179_ ? static_cast<uint16_t>(kHeight - 1 - n) : n;
      const uint8_t* src = frame ? frame + static_cast<uint32_t>(y) * kStride : nullptr;
      if (!src) {
        memset(row, 0xFF, sizeof(row));
      } else if (invert) {
        for (int i = 0; i < kStride; ++i)
          row[i] = static_cast<uint8_t>(~src[i]);
      } else {
        memcpy(row, src, kStride);
      }
      write_(row, kStride);
    }
    memset(row, 0xFF, sizeof(row));
    if (is8179_)
      for (uint16_t i = 0; i < hidden; ++i)
        write_(row, kStride);
    gpio_set_level(board::kEpdCs, 1);
  }

  // BUSY is LOW while the controller works and HIGH when idle.
  void wait_idle_(const char* what) {
    const uint32_t start = xteink_s3::millis();
    delay_ms(1);
    while (gpio_get_level(board::kEpdBusy) == 0) {
      delay_ms(1);
      if (xteink_s3::millis() - start > 30000) {
        ESP_LOGE(kTag, "BUSY stuck: %s", what);
        old_plane_valid_ = false;
        need_full_clear_ = true;
        return;
      }
    }
  }

  void reset_() {
    gpio_set_level(board::kEpdRst, 1);
    delay_ms(10);
    gpio_set_level(board::kEpdRst, 0);
    delay_ms(10);
    gpio_set_level(board::kEpdRst, 1);
    delay_ms(60);
  }

  void init_controller_() {
    if (is8179_) {
      command_data_(0x00, {0x3F, 0x0A});              // panel setting
      command_data_(0x61, {0x03, 0x20, 0x02, 0x58});  // 800 x 600
      command_data_(0x65, {0x00, 0x00, 0x00, 0x00});  // gate/source start
      command_data_(0x03, {0x20});                    // power-off sequence
      command_data_(0x06, {0x25, 0x25, 0x3C, 0x25});  // booster soft start
      command_data_(0xE1, {0x02});                    // gate scan
      command_data_(0xE3, {0x22});                    // power saving
    } else {
      command_data_(0x00, {0x37, 0x4D});
      command_data_(0x61, {0x03, 0x20, 0x02, 0x58});
      command_data_(0x65, {0x00, 0x00, 0x00, 0x00});
      command_data_(0x03, {0x20});
      if (board::kUc8279Pll)  // the X4 Pro sets the frame rate; the X4 Classic leaves it
        command_data_(0x30, {board::kUc8279Pll});
      command_data_(0xE1, {0x02});
    }
    screen_on_ = false;
    asleep_ = false;
    old_plane_valid_ = false;
    need_full_clear_ = true;
  }

  void wake_if_needed_() {
    if (!asleep_)
      return;
    reset_();
    init_controller_();
  }

  void display_(const uint8_t* frame, Mode mode, bool turn_off) {
    wake_if_needed_();
    wait_idle_("pre-refresh");
    const bool fast = mode == Mode::Fast && !need_full_clear_ && old_plane_valid_;
    const uint32_t t0 = xteink_s3::millis();

    plane_(0x13, frame, false);  // NEW
    if (!fast) {
      // OLD = the complement for a scrub (every pixel takes part), white for
      // a clean flash. A differential turn keeps the frame already in OLD.
      plane_(0x10, mode == Mode::Scrub ? frame : nullptr, mode == Mode::Scrub);
    }

    start_refresh_(fast);
    wait_idle_("refresh");
    if (fast)
      command_(0x92);  // partial out
    if (is8179_)
      command_data_(0x50, {0xA9, 0x07});  // idle border setting

    // OLD = what is now on screen, for the next differential turn.
    plane_(0x10, frame, false);
    old_plane_valid_ = true;
    need_full_clear_ = false;

    if (turn_off) {
      command_(0x02);
      wait_idle_("power-off");
      screen_on_ = false;
    }
    ESP_LOGI(kTag, "refresh %s took %lums", fast ? "FAST" : mode == Mode::Scrub ? "HALF" : "FULL",
             static_cast<unsigned long>(xteink_s3::millis() - t0));
  }

  // Refresh set-up, in the stock firmware's order.
  void start_refresh_(bool fast) {
    if (is8179_)
      command_data_(0x50, {0x29, 0x07});
    else
      command_data_(0x50, {static_cast<uint8_t>(fast ? 0xD7 : 0x97)});
    command_data_(0xE0, {0x02});
    command_data_(0xE5, {static_cast<uint8_t>(fast ? 0x5A : 0x1E)});  // fast: shorter waveform
    if (is8179_)
      command_data_(0x00, {0x1F, 0x0A});  // OTP waveforms
    if (fast) {
      command_data_(0x03, {0x20});
      command_data_(0xE1, {0x02});
    }
    if (!screen_on_) {
      command_(0x04);  // power on
      wait_idle_("power-on");
      screen_on_ = true;
    }
    if (fast) {
      command_(0x91);  // partial in
      if (!is8179_) {
        // The UC8279 needs a window for a partial refresh: the whole panel,
        // in gate lines 120..599.
        constexpr uint16_t xe = kWidth - 1, ys = kGates - kHeight, ye = kGates - 1;
        command_data_(0x90, {0x00, 0x00, static_cast<uint8_t>(xe >> 8), static_cast<uint8_t>(xe | 0x07),
                             static_cast<uint8_t>(ys >> 8), static_cast<uint8_t>(ys & 0xFF),
                             static_cast<uint8_t>(ye >> 8), static_cast<uint8_t>(ye & 0xFF), 0x01});
      }
    }
    if (!is8179_)
      command_data_(0x00, {0x17, 0x4D});  // after power-on, or it doesn't stick
    command_(0x12);                       // refresh
    // Let BUSY drop before waiting for it to rise again.
    const uint32_t t0 = xteink_s3::millis();
    while (gpio_get_level(board::kEpdBusy) == 1 && xteink_s3::millis() - t0 < 50)
      delay_ms(1);
  }
};

}  // namespace xteink_s3

// The X4 Classic's or X4 Pro's display, whichever controller this unit has.
class EInkDisplay final : public microreader::IDisplay {
 public:
  void begin() {
    // The deep-sleep path holds RESET HIGH; let go so the probe can pulse it.
    gpio_hold_dis(board::kEpdRst);
    controller_ = xteink_s3::detect_controller();
    if (controller_ == xteink_s3::Controller::SSD1677) {
      ssd_.begin();
      active_ = &ssd_;
    } else {
      uc_.begin(controller_);
      active_ = &uc_;
    }
  }

  xteink_s3::Controller controller() const {
    return controller_;
  }

  // Serial-upload LUTs are in the SSD1677's format.
  void set_grayscale_lut(const uint8_t* lut) {
    if (controller_ == xteink_s3::Controller::SSD1677)
      ssd_.set_grayscale_lut(lut);
  }
  void set_grayscale_revert_lut(const uint8_t* lut) {
    if (controller_ == xteink_s3::Controller::SSD1677)
      ssd_.set_grayscale_revert_lut(lut);
  }

  void full_refresh(const uint8_t* pixels, microreader::RefreshMode mode, bool turnOffScreen) override {
    active_->full_refresh(pixels, mode, turnOffScreen);
  }
  void partial_refresh(const uint8_t* new_pixels, const uint8_t* prev_pixels) override {
    active_->partial_refresh(new_pixels, prev_pixels);
  }
  void write_ram_bw(const uint8_t* data) override {
    active_->write_ram_bw(data);
  }
  void write_ram_red(const uint8_t* data) override {
    active_->write_ram_red(data);
  }
  void grayscale_refresh(bool turnOffScreen) override {
    active_->grayscale_refresh(turnOffScreen);
  }
  void grayscale_refresh_1pass(bool turnOffScreen) override {
    active_->grayscale_refresh_1pass(turnOffScreen);
  }
  void revert_grayscale(const uint8_t* prev_pixels) override {
    active_->revert_grayscale(prev_pixels);
  }
  void partial_refresh_region(int x, int y, int w, int h, const uint8_t* buf, int stride) override {
    active_->partial_refresh_region(x, y, w, h, buf, stride);
  }
  void deep_sleep() override {
    active_->deep_sleep();
  }
  void set_rotation(microreader::Rotation r) override {
    active_->set_rotation(r);
  }
  bool in_grayscale_mode() const override {
    return active_->in_grayscale_mode();
  }
  bool is_busy() const override {
    return active_->is_busy();
  }
  bool uc_grayscale() const override {
    return active_->uc_grayscale();
  }
  bool can_show_gray() const override {
    return active_->can_show_gray();
  }

 private:
  xteink_s3::Controller controller_ = xteink_s3::Controller::SSD1677;
  Ssd1677Display ssd_;
  xteink_s3::UcPanel800 uc_;
  microreader::IDisplay* active_ = &ssd_;
};
