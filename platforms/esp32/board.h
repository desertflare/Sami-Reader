#pragma once

// Board profiles: every pin and hardware choice that differs between the
// readers Sami runs on, in one place. The rest of platforms/esp32 reads its
// pins from here and picks code paths with the BOARD_* switches below, so a
// new reader starts as one more profile in this file.
//
// One profile is chosen per build (platformio.ini passes the define):
//
//   (no define)       Xteink X4          ESP32-C3, SSD1677 800x480 panel
//   MICROREADER_X3    Xteink X3          ESP32-C3, UC8253/UC8279 792x528 panel
//   MICROREADER_X4C   Xteink X4 Classic  ESP32-S3, SSD1677/UC8179/UC8279 800x480
//
// Switches (each is 0 or 1):
//   BOARD_DISPLAY_X3_UC       X3 display driver (epd_x3.h), else SSD1677 (epd.h)
//   BOARD_DISPLAY_X4C_MULTI   X4 Classic: SSD1677 or an UltraChip part, found at boot
//   BOARD_BUTTONS_ADC         front/side buttons on two ADC resistor ladders
//   BOARD_BUTTONS_GPIO        one GPIO per button
//   BOARD_BATTERY_ADC         battery voltage on an ADC pin (x2 divider)
//   BOARD_BATTERY_BQ27220     TI BQ27220 fuel gauge over I2C
//   BOARD_BATTERY_CW2017      CellWise CW2017 fuel gauge over I2C
//   BOARD_SD_SPI              SD card on the display's SPI bus
//   BOARD_SD_SDMMC            SD card on the S3's own SD/MMC controller
//   BOARD_SD_POWER_SWITCH     the SD card's power goes through a switch (kSdPower)
//   BOARD_USB_SENSE_GPIO      USB presence read from a GPIO (else the USB serial port)
//   BOARD_BUILTIN_FONTS       reader fonts stored ready to use in the firmware
//                             (else unpacked into the "spiffs" partition)
//
// (Settings' "Switch to app0/app1" and font-partition items are X4-only; the
// shared screen code checks the MICROREADER_* defines for that, see
// lib/microreader/screens/SettingsScreen.cpp.)

#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "sdkconfig.h"

#if defined(MICROREADER_X3) && defined(MICROREADER_X4C)
#error "Choose one board: MICROREADER_X3 or MICROREADER_X4C"
#endif
// The X4 Classic is the only ESP32-S3 board, and needs an S3 build.
#if defined(CONFIG_IDF_TARGET_ESP32S3) != defined(MICROREADER_X4C)
#error "MICROREADER_X4C goes with an ESP32-S3 build (pio run -e esp32s3-x4c), and only there"
#endif

#if defined(MICROREADER_X4C)
// ---------------------------------------------------------------------------
// Xteink X4 Classic (X4 V2): ESP32-S3, 16 MB flash, 8 MB PSRAM, 800x480 panel
// with no touch and no front light. Pins from the FreeInk SDK's
// XTEINK_X4_CLASSIC profile (MIT; recovered from the stock firmware and
// checked on hardware there) — see THIRD_PARTY.md.
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_X4C_MULTI 1
#define BOARD_BUTTONS_ADC 0
#define BOARD_BUTTONS_GPIO 1
#define BOARD_BATTERY_ADC 0
#define BOARD_BATTERY_BQ27220 0
#define BOARD_BATTERY_CW2017 1
#define BOARD_SD_SPI 0
#define BOARD_SD_SDMMC 1
#define BOARD_SD_POWER_SWITCH 1
#define BOARD_USB_SENSE_GPIO 0
#define BOARD_BUILTIN_FONTS 1

namespace board {
inline constexpr const char* kName = "Xteink X4 Classic";

// Display (write-only SPI: no MISO; the controller is read by bit-banging).
inline constexpr gpio_num_t kEpdSclk = GPIO_NUM_12;
inline constexpr gpio_num_t kEpdMosi = GPIO_NUM_11;
inline constexpr gpio_num_t kEpdCs = GPIO_NUM_13;
inline constexpr gpio_num_t kEpdDc = GPIO_NUM_14;
inline constexpr gpio_num_t kEpdRst = GPIO_NUM_10;
inline constexpr gpio_num_t kEpdBusy = GPIO_NUM_18;
inline constexpr gpio_num_t kSpiMiso = GPIO_NUM_NC;
inline constexpr spi_host_device_t kEpdSpiHost = SPI2_HOST;
inline constexpr int kEpdSpiHz = 10 * 1000 * 1000;  // what every Xteink profile in the SDK uses

// Master peripheral/panel power rail: HIGH while running, held HIGH through
// deep sleep (letting it drop turns the reader off instead of sleeping).
inline constexpr gpio_num_t kPowerRail = GPIO_NUM_1;

// SD card: 1-bit SD/MMC. GPIO6 switches the card's power, active LOW.
inline constexpr gpio_num_t kSdClk = GPIO_NUM_41;
inline constexpr gpio_num_t kSdCmd = GPIO_NUM_42;
inline constexpr gpio_num_t kSdD0 = GPIO_NUM_40;
inline constexpr gpio_num_t kSdPower = GPIO_NUM_6;
inline constexpr int kSdPowerOnLevel = 0;

// Buttons: active LOW, internal pull-ups. Same roles as the X4's buttons:
// four bottom keys (Back, Confirm, Left, Right) and two side keys (Up, Down).
inline constexpr gpio_num_t kBtnBack = GPIO_NUM_9;
inline constexpr gpio_num_t kBtnConfirm = GPIO_NUM_8;
inline constexpr gpio_num_t kBtnLeft = GPIO_NUM_5;
inline constexpr gpio_num_t kBtnRight = GPIO_NUM_2;
inline constexpr gpio_num_t kBtnUp = GPIO_NUM_0;  // boot strap pin; fine as a button
inline constexpr gpio_num_t kBtnDown = GPIO_NUM_7;
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_3;

// CW2017 fuel gauge on the shared I2C bus (with the RTC at 0x51).
inline constexpr gpio_num_t kGaugeSda = GPIO_NUM_39;
inline constexpr gpio_num_t kGaugeScl = GPIO_NUM_38;
inline constexpr uint8_t kGaugeAddr = 0x63;
}  // namespace board

#elif defined(MICROREADER_X3)
// ---------------------------------------------------------------------------
// Xteink X3: ESP32-C3, 792x528 panel (UC8253 or UC8279, found at boot).
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 1
#define BOARD_DISPLAY_X4C_MULTI 0
#define BOARD_BUTTONS_ADC 1
#define BOARD_BUTTONS_GPIO 0
#define BOARD_BATTERY_ADC 0
#define BOARD_BATTERY_BQ27220 1
#define BOARD_BATTERY_CW2017 0
#define BOARD_SD_SPI 1
#define BOARD_SD_SDMMC 0
#define BOARD_SD_POWER_SWITCH 1
#define BOARD_USB_SENSE_GPIO 0  // GPIO20 is the gauge's I2C data line here
#define BOARD_BUILTIN_FONTS 1

namespace board {
inline constexpr const char* kName = "Xteink X3";

inline constexpr gpio_num_t kEpdSclk = GPIO_NUM_8;
inline constexpr gpio_num_t kEpdMosi = GPIO_NUM_10;
inline constexpr gpio_num_t kEpdCs = GPIO_NUM_21;
inline constexpr gpio_num_t kEpdDc = GPIO_NUM_4;
inline constexpr gpio_num_t kEpdRst = GPIO_NUM_5;
inline constexpr gpio_num_t kEpdBusy = GPIO_NUM_6;
inline constexpr gpio_num_t kSpiMiso = GPIO_NUM_7;  // shared with the SD card
inline constexpr spi_host_device_t kEpdSpiHost = SPI2_HOST;

// SD card on the display's SPI bus, behind a power switch (active HIGH) that
// must stay on through deep sleep: letting it float can cut power on the X3.
inline constexpr gpio_num_t kSdCs = GPIO_NUM_12;
inline constexpr gpio_num_t kSdPower = GPIO_NUM_13;
inline constexpr int kSdPowerOnLevel = 1;

// Buttons: two ADC resistor ladders plus a digital power button.
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_3;

// BQ27220 fuel gauge: SDA = GPIO20, SCL = GPIO0.
inline constexpr gpio_num_t kGaugeSda = GPIO_NUM_20;
inline constexpr gpio_num_t kGaugeScl = GPIO_NUM_0;
inline constexpr uint8_t kGaugeAddr = 0x55;
}  // namespace board

#else
// ---------------------------------------------------------------------------
// Xteink X4: ESP32-C3, 800x480 SSD1677 panel.
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_X4C_MULTI 0
#define BOARD_BUTTONS_ADC 1
#define BOARD_BUTTONS_GPIO 0
#define BOARD_BATTERY_ADC 1
#define BOARD_BATTERY_BQ27220 0
#define BOARD_BATTERY_CW2017 0
#define BOARD_SD_SPI 1
#define BOARD_SD_SDMMC 0
#define BOARD_SD_POWER_SWITCH 0
#define BOARD_USB_SENSE_GPIO 1
#define BOARD_BUILTIN_FONTS 0

namespace board {
inline constexpr const char* kName = "Xteink X4";

inline constexpr gpio_num_t kEpdSclk = GPIO_NUM_8;
inline constexpr gpio_num_t kEpdMosi = GPIO_NUM_10;
inline constexpr gpio_num_t kEpdCs = GPIO_NUM_21;
inline constexpr gpio_num_t kEpdDc = GPIO_NUM_4;
inline constexpr gpio_num_t kEpdRst = GPIO_NUM_5;
inline constexpr gpio_num_t kEpdBusy = GPIO_NUM_6;
inline constexpr gpio_num_t kSpiMiso = GPIO_NUM_7;  // shared with the SD card
inline constexpr spi_host_device_t kEpdSpiHost = SPI2_HOST;
inline constexpr int kEpdSpiHz = 40 * 1000 * 1000;

// SD card on the display's SPI bus, powered directly.
inline constexpr gpio_num_t kSdCs = GPIO_NUM_12;

// Buttons: two ADC resistor ladders plus a digital power button.
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_3;

// Battery voltage through a x2 divider on GPIO0 (ADC1 channel 0).
// USB presence: GPIO20 (U0RXD) reads HIGH while a cable is attached.
inline constexpr gpio_num_t kUsbSense = GPIO_NUM_20;
}  // namespace board
#endif
