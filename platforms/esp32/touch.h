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
// GT911 (X4 Pro): register map and bring-up from the FreeInk SDK's
// InputManager and XTEINK_X4_PRO profile (MIT) — see THIRD_PARTY.md.

#include <cstdint>

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c_bus.h"
#include "microreader/display/DrawBuffer.h"

#if BOARD_TOUCH_GT911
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
};
#endif  // BOARD_TOUCH_GT911

}  // namespace touch

#endif  // BOARD_HAS_TOUCH
