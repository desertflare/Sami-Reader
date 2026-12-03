#pragma once

// The board's I2C bus, shared by everything on it: the battery gauge (X3,
// X4 Classic, X4 Pro), the touch panel (X4 Pro, Picco), and the Picco's
// charger and front light. One bus handle, created
// on first use; the ESP-IDF I2C master driver serialises transactions from
// different tasks on it.

#include "board.h"

#if BOARD_BATTERY_BQ27220 || BOARD_BATTERY_CW2017 || BOARD_TOUCH_GT911 || BOARD_TOUCH_TMA525C || \
    BOARD_CHARGER_SGM41562 || BOARD_FRONTLIGHT_I2C
#define BOARD_HAS_I2C 1
#include "driver/i2c_master.h"

namespace board_i2c {

inline i2c_master_bus_handle_t& handle_() {
  static i2c_master_bus_handle_t h = nullptr;
  return h;
}

// Create the bus if it isn't there yet. Call it from one task before others
// use the bus (app_main does, for boards with a touch panel).
inline i2c_master_bus_handle_t bus() {
  i2c_master_bus_handle_t& h = handle_();
  if (h)
    return h;
  i2c_master_bus_config_t cfg{};
  cfg.i2c_port = I2C_NUM_0;
  cfg.sda_io_num = board::kI2cSda;
  cfg.scl_io_num = board::kI2cScl;
  cfg.clk_source = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt = 7;
  cfg.flags.enable_internal_pullup = true;
  if (i2c_new_master_bus(&cfg, &h) != ESP_OK)
    h = nullptr;
  return h;
}

// A device on the bus at `addr`, or nullptr.
inline i2c_master_dev_handle_t add_device(uint8_t addr, uint32_t hz = 400000) {
  i2c_master_bus_handle_t b = bus();
  if (!b)
    return nullptr;
  i2c_device_config_t dev{};
  dev.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dev.device_address = addr;
  dev.scl_speed_hz = hz;
  i2c_master_dev_handle_t d = nullptr;
  if (i2c_master_bus_add_device(b, &dev, &d) != ESP_OK)
    return nullptr;
  return d;
}

}  // namespace board_i2c
#else
#define BOARD_HAS_I2C 0
#endif
