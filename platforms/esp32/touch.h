#pragma once

// Touch panels, for readers that have one instead of the X4's four front
// buttons. Esp32InputSource (input.h) polls the panel from its own task and
// turns what the finger does into Sami's inputs:
//
//   - a tap on the bottom edge of the screen, where the ◀ ▶ ▼ ▲ hints are
//     drawn, presses that button;
//   - any other finished touch goes to the screen as a stroke (where it went
//     down, where it lifted), and the screen decides what a tap or a swipe
//     there means (see DrawBuffer::touch_gesture and the screens' update());
//   - the X4 Pro's touch Home key is ◀.
//
// Coordinates are panel pixels: frame-buffer columns 0..799 and rows 0..479,
// the same pixels the display driver sends.
//
// GT911 (X4 Pro) and TMA525C (Picco): register maps, report formats and
// bring-up from the FreeInk SDK's InputManager and its XTEINK_X4_PRO and
// PICCO profiles (MIT) — see THIRD_PARTY.md.

#include <cstdint>

#include "board.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c_bus.h"
#include "microreader/display/DrawBuffer.h"
#if BOARD_TOUCH_TMA525C
#include "driver/rtc_io.h"
#endif

#if BOARD_TOUCH_GT911 || BOARD_TOUCH_TMA525C
#define BOARD_HAS_TOUCH 1
#else
#define BOARD_HAS_TOUCH 0
#endif

#if BOARD_HAS_TOUCH

namespace touch {

// One sample of the panel.
struct Sample {
  bool down = false;  // a finger is on the screen
  int16_t x = 0;      // panel column
  int16_t y = 0;      // panel row
  bool home = false;  // the touch Home key is held (X4 Pro)
};

#if BOARD_TOUCH_TMA525C
// The TMA525C can stay quiet while a finger rests still, and reports the
// lift; only a long silence counts as a lift.
inline constexpr uint32_t kLiftTimeoutMs = 1500;
#else
// The GT911 reports continuously while touched.
inline constexpr uint32_t kLiftTimeoutMs = 400;
#endif

#if BOARD_TOUCH_GT911
// Goodix GT911 on the shared I2C bus.
class Panel {
 public:
  bool begin() {
    // Its power switch first (the deep-sleep path holds it off), then the
    // reset dance: the INT level while RST rises picks the address.
    gpio_set_direction(board::kTouchPower, GPIO_MODE_OUTPUT);
    gpio_set_level(board::kTouchPower, board::kTouchPowerOnLevel);
    gpio_hold_dis(board::kTouchPower);
    gpio_set_level(board::kTouchPower, board::kTouchPowerOnLevel);
    vTaskDelay(pdMS_TO_TICKS(50));

    i2c_master_bus_handle_t bus = board_i2c::bus();
    if (!bus)
      return false;
    uint8_t addr = 0;
    for (int level = 0; level < 2 && !addr; ++level) {
      reset_(level);
      if (i2c_master_probe(bus, board::kTouchAddr, 50) == ESP_OK)
        addr = board::kTouchAddr;
      else if (i2c_master_probe(bus, board::kTouchAddrAlt, 50) == ESP_OK)
        addr = board::kTouchAddrAlt;
    }
    if (!addr) {
      ESP_LOGW(kTag, "GT911 not found");
      return false;
    }
    dev_ = board_i2c::add_device(addr);
    ESP_LOGI(kTag, "GT911 at 0x%02X", addr);
    return dev_ != nullptr;
  }

  // Read the latest report. False when there is nothing new.
  bool read(Sample& s) {
    if (!dev_)
      return false;
    uint8_t status = 0;
    if (!read_reg_(0x814E, &status, 1) || !(status & 0x80))
      return false;  // no new report
    s.home = (status & 0x10) != 0;
    const uint8_t count = status & 0x0F;
    s.down = false;
    if (count > 0) {
      uint8_t p[8] = {};
      if (read_reg_(0x8150, p, sizeof(p))) {
        // The X4 Pro's GT911 starts each point with X; it is mounted
        // portrait (0..480 x 0..800), so swap the axes and flip Y.
        const int raw_x = p[0] | (p[1] << 8);
        const int raw_y = p[2] | (p[3] << 8);
        s.x = static_cast<int16_t>(clamp_(raw_y, 799));
        s.y = static_cast<int16_t>(479 - clamp_(raw_x, 479));
        s.down = true;
      }
    }
    const uint8_t clear[3] = {0x81, 0x4E, 0x00};
    i2c_master_transmit(dev_, clear, sizeof(clear), 20);
    return true;
  }

 private:
  static constexpr const char* kTag = "touch";
  i2c_master_dev_handle_t dev_ = nullptr;

  static int clamp_(int v, int hi) {
    return v < 0 ? 0 : v > hi ? hi : v;
  }

  void reset_(int int_level) {
    gpio_set_direction(board::kTouchInt, GPIO_MODE_OUTPUT);
    gpio_set_direction(board::kTouchRst, GPIO_MODE_OUTPUT);
    gpio_set_level(board::kTouchRst, 0);
    gpio_set_level(board::kTouchInt, int_level);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(board::kTouchRst, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(board::kTouchInt, int_level);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_direction(board::kTouchInt, GPIO_MODE_INPUT);
    vTaskDelay(pdMS_TO_TICKS(50));
  }

  bool read_reg_(uint16_t reg, uint8_t* out, size_t len) {
    const uint8_t r[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
    return i2c_master_transmit_receive(dev_, r, sizeof(r), out, len, 20) == ESP_OK;
  }

 public:
  // Nothing to do before deep sleep: the sleep path switches its power off.
  void sleep() {}
};
#endif  // BOARD_TOUCH_GT911

#if BOARD_TOUCH_TMA525C
// Parade TMA525C (PIP protocol) on the shared I2C bus. Every read is a
// 2-byte little-endian length, then the whole report again from its start;
// length 0 means nothing is waiting. INT is LOW while a report waits.
class Panel {
 public:
  bool begin() {
    gpio_config_t in{};
    in.pin_bit_mask = 1ULL << board::kTouchInt;
    in.mode = GPIO_MODE_INPUT;
    in.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&in);  // also takes the pad back from the RTC (sleep pulls it down)
    gpio_config_t out{};
    out.pin_bit_mask = (1ULL << board::kTouchRst) | (1ULL << board::kTouchSleepPulldown);
    out.mode = GPIO_MODE_INPUT;
    gpio_config(&out);
    gpio_set_direction(board::kTouchRst, GPIO_MODE_OUTPUT);

    if (!board_i2c::bus())
      return false;
    dev_ = board_i2c::add_device(board::kTouchAddr);
    if (!dev_)
      return false;

    // Reset: HIGH, 1 ms, LOW 10 ms, HIGH, then 50 ms.
    gpio_set_level(board::kTouchRst, 1);
    vTaskDelay(pdMS_TO_TICKS(1));
    gpio_set_level(board::kTouchRst, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(board::kTouchRst, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    uint8_t buf[kBufSize];
    // Drain the reset report and anything else queued.
    for (int i = 0; i < 4 && int_low_(); ++i) {
      vTaskDelay(pdMS_TO_TICKS(100));
      read_report_(buf, sizeof(buf));
    }

    // Read the HID descriptor (register 0x0001): byte 2 is the mode.
    uint8_t mode = 0;
    for (int attempt = 0; attempt < 3 && mode == 0; ++attempt) {
      const uint8_t reg[2] = {0x01, 0x00};
      if (i2c_master_transmit(dev_, reg, sizeof(reg), 50) != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(120));
        continue;
      }
      if (wait_int_(500) && read_report_(buf, sizeof(buf)) >= 3)
        mode = buf[2];
    }
    if (mode == kModeBootloader) {
      // Start the touch application: bootloader packet SOP(01) cmd(3B)
      // len(0000) crc(LE) EOP(17), through output register 0x0004.
      uint8_t pkt[] = {0x04, 0x00, 0x0B, 0x00, 0x40, 0x00, 0x01, 0x3B, 0x00, 0x00, 0x00, 0x00, 0x17};
      const uint16_t crc = crc16_(&pkt[6], 4);
      pkt[10] = crc & 0xFF;
      pkt[11] = crc >> 8;
      i2c_master_transmit(dev_, pkt, sizeof(pkt), 50);
      if (wait_int_(500))
        read_report_(buf, sizeof(buf));
      mode = kModeApp;
    }
    if (mode != kModeApp) {
      ESP_LOGW(kTag, "TMA525C not answering (mode 0x%02X)", mode);
      return false;
    }
    // Leave sleep (SET_POWER on), even when the app already runs.
    const uint8_t wake[] = {0x05, 0x00, 0x00, 0x08};
    if (i2c_master_transmit(dev_, wake, sizeof(wake), 50) == ESP_OK) {
      const uint32_t t0 = now_ms_();
      while (now_ms_() - t0 < 500 && wait_int_(500 - (now_ms_() - t0))) {
        const uint16_t len = read_report_(buf, sizeof(buf));
        if (len >= 5 && buf[2] == 0xF0 && (buf[3] & 0x03) == 0 && (buf[4] & 0x0F) == 0x08)
          break;
        vTaskDelay(pdMS_TO_TICKS(1));
      }
    }
    ready_ = true;
    ESP_LOGI(kTag, "TMA525C ready");
    return true;
  }

  // Read the latest report. False when there is nothing new.
  bool read(Sample& s) {
    if (!ready_ || !int_low_())
      return false;
    uint8_t buf[kBufSize];
    const uint16_t len = read_report_(buf, sizeof(buf));
    if (len < 7 || buf[2] != 0x01)  // 0x01: touch report
      return false;
    const uint8_t count = buf[5] & 0x1F;
    s.home = false;
    s.down = false;
    // 10-byte records from byte 7: record byte 1 bits 5-6 are the event
    // (3 = lift-off), bytes 2-3 X and 4-5 Y, little endian.
    for (uint8_t i = 0; i < count && 7 + (i + 1) * 10 <= len; ++i) {
      const uint8_t* rec = &buf[7 + i * 10];
      if (((rec[1] >> 5) & 0x03) == 3)
        continue;
      const int x = rec[2] | (rec[3] << 8);
      const int y = rec[4] | (rec[5] << 8);
      if (x > 480 || y > 800)
        continue;
      // The digitizer is portrait, 480 x 800, read upside down by the stock
      // firmware (480 - X, 800 - Y); on the panel's axes that is column
      // 800 - Y and row X - 1.
      s.x = static_cast<int16_t>(clamp_(800 - y, 799));
      s.y = static_cast<int16_t>(clamp_(x - 1, 479));
      s.down = true;
      break;  // the first finger is enough
    }
    return true;
  }

  // Before deep sleep: SET_POWER(sleep), then pull RST, INT and GPIO12 down
  // in the RTC domain (which keeps them through sleep), as the stock
  // firmware does.
  void sleep() {
    if (dev_) {
      const uint8_t cmd[] = {0x05, 0x00, 0x01, 0x08};
      uint8_t buf[16];
      if (i2c_master_transmit(dev_, cmd, sizeof(cmd), 50) == ESP_OK && wait_int_(500))
        read_report_(buf, sizeof(buf));
    }
    ready_ = false;
    for (gpio_num_t pin : {board::kTouchRst, board::kTouchInt, board::kTouchSleepPulldown}) {
      rtc_gpio_init(pin);
      rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_ONLY);
      rtc_gpio_pullup_dis(pin);
      rtc_gpio_pulldown_en(pin);
    }
  }

 private:
  static constexpr const char* kTag = "touch";
  static constexpr uint8_t kModeApp = 0xF7;
  static constexpr uint8_t kModeBootloader = 0xFF;
  static constexpr size_t kBufSize = 128;
  i2c_master_dev_handle_t dev_ = nullptr;
  bool ready_ = false;

  static int clamp_(int v, int hi) {
    return v < 0 ? 0 : v > hi ? hi : v;
  }
  static uint32_t now_ms_() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
  }
  static bool int_low_() {
    return gpio_get_level(board::kTouchInt) == 0;
  }
  static bool wait_int_(uint32_t timeout_ms) {
    const uint32_t t0 = now_ms_();
    while (!int_low_()) {
      if (now_ms_() - t0 > timeout_ms)
        return false;
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    return true;
  }

  // One report into buf; its length, or 0.
  uint16_t read_report_(uint8_t* buf, size_t cap) {
    uint8_t head[2] = {};
    if (i2c_master_receive(dev_, head, sizeof(head), 50) != ESP_OK)
      return 0;
    const uint16_t len = static_cast<uint16_t>(head[0] | (head[1] << 8));
    if (len < 2 || len > cap)
      return 0;
    if (i2c_master_receive(dev_, buf, len, 50) != ESP_OK)
      return 0;
    return len;
  }

  // CRC-16/CCITT-FALSE, the PIP bootloader packet's checksum.
  static uint16_t crc16_(const uint8_t* p, size_t n) {
    uint16_t crc = 0xFFFF;
    while (n--) {
      crc ^= static_cast<uint16_t>(*p++) << 8;
      for (int b = 0; b < 8; ++b)
        crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
    }
    return crc;
  }
};
#endif  // BOARD_TOUCH_TMA525C

}  // namespace touch

#endif  // BOARD_HAS_TOUCH
