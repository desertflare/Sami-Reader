#pragma once

// The Boox Picco's helpers on its shared I2C bus (board.h): the SGM41562
// charger and the front light's LED driver. Register values from the FreeInk
// SDK (MIT), which recovered them from the stock firmware — see
// THIRD_PARTY.md.

#include "board.h"
#include "i2c_bus.h"

#if BOARD_CHARGER_SGM41562 || BOARD_FRONTLIGHT_I2C

namespace picco_i2c {

inline bool read_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t& out) {
  return dev && i2c_master_transmit_receive(dev, &reg, 1, &out, 1, 50) == ESP_OK;
}

inline bool write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value) {
  const uint8_t b[2] = {reg, value};
  return dev && i2c_master_transmit(dev, b, sizeof(b), 50) == ESP_OK;
}

// Change only the `mask` bits of a register.
inline bool update_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t old = 0;
  if (!read_reg(dev, reg, old))
    return false;
  const uint8_t next = static_cast<uint8_t>((old & ~mask) | (value & mask));
  return next == old || write_reg(dev, reg, next);
}

#if BOARD_CHARGER_SGM41562
inline i2c_master_dev_handle_t charger() {
  static i2c_master_dev_handle_t dev = board_i2c::add_device(board::kChargerAddr);
  return dev;
}

// The stock firmware's charger set-up, in its order. The Picco's cell is a
// high-voltage one: the stock firmware charges it to 4.35 V. Like the stock
// firmware, only when register 0x0B reads 0.
inline bool configure_charger() {
  i2c_master_dev_handle_t dev = charger();
  uint8_t gate = 0xFF;
  if (!read_reg(dev, 0x0B, gate) || gate != 0)
    return false;
  static const uint8_t steps[][3] = {
      // {register, mask, value}
      {0x05, 0x60, 0x00}, {0x02, 0x7F, 0x3E}, {0x06, 0x80, 0x80}, {0x01, 0x08, 0x00},
      {0x04, 0xFE, 0xAA},  // charge voltage 4.35 V
      {0x0C, 0x02, 0x00}, {0x0D, 0xF8, 0x48}, {0x01, 0xE0, 0x00},
  };
  for (const auto& st : steps)
    if (!update_reg(dev, st[0], st[1], st[2]))
      return false;
  return true;
}

// Charger status (register 0x08): bit 1 = USB power, bits 4:3 = 1 or 2
// while charging, 3 when done.
inline bool charging(bool& known) {
  uint8_t st = 0;
  known = read_reg(charger(), 0x08, st);
  if (!known)
    return false;
  const uint8_t phase = (st >> 3) & 0x03;
  return (st & 0x02) && (phase == 1 || phase == 2);
}
#endif

#if BOARD_FRONTLIGHT_I2C
// Front light off: clear both channel enables, then standby (register 0
// bit 7), as the stock firmware does.
inline void light_off() {
  static i2c_master_dev_handle_t dev = board_i2c::add_device(board::kLightAddr);
  if (!dev)
    return;
  update_reg(dev, 0x00, 0x14, 0x00);
  update_reg(dev, 0x00, 0x0B, 0x00);
  update_reg(dev, 0x00, 0x80, 0x80);
}
#endif

}  // namespace picco_i2c

#endif
