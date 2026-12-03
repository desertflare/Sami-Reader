#pragma once

// Board profiles: every pin and hardware choice that differs between the
// readers Sami runs on, in one place. The rest of platforms/esp32 reads its
// pins from here and picks code paths with the BOARD_* switches below, so a
// new reader starts as one more profile in this file.
//
// One profile is chosen per build (platformio.ini passes the define):
//
//   (no define)         Xteink X4          ESP32-C3, SSD1677 800x480 panel
//   MICROREADER_X3      Xteink X3          ESP32-C3, UC8253/UC8279 792x528 panel
//   MICROREADER_X4C     Xteink X4 Classic  ESP32-S3, SSD1677/UC8179/UC8279 800x480
//   MICROREADER_X4PRO   Xteink X4 Pro      ESP32-S3, as the X4 Classic + touch, front light
//   MICROREADER_PICCO   Boox Picco         ESP32-S3, SSD1677/SSD2677 800x480, touch
//
// Switches (each is 0 or 1; the ones a profile leaves out are 0, see the end
// of this file):
//   BOARD_DISPLAY_X3_UC       X3 display driver (epd_x3.h), else SSD1677 (epd.h)
//   BOARD_DISPLAY_XTEINK_S3   X4 Classic / X4 Pro: SSD1677 or an UltraChip
//                             part, found at boot (epd_xteink_s3.h)
//   BOARD_DISPLAY_PICCO       Boox Picco: one of four panels, found at boot
//                             (epd_picco.h)
//   BOARD_BUTTONS_ADC         front/side buttons on two ADC resistor ladders
//   BOARD_BUTTONS_GPIO        one GPIO per button (missing ones are GPIO_NUM_NC)
//   BOARD_TOUCH_GT911         Goodix GT911 touch panel standing in for the
//                             missing buttons (touch.h)
//   BOARD_TOUCH_TMA525C       Parade TMA525C touch panel, the same job (touch.h)
//   BOARD_FRONTLIGHT_PWM      front light on two PWM pins (kept off for now)
//   BOARD_FRONTLIGHT_I2C      front light behind an I2C LED driver (kept off)
//   BOARD_BATTERY_ADC         battery voltage on an ADC pin (x2 divider)
//   BOARD_BATTERY_BQ27220     TI BQ27220 fuel gauge over I2C
//   BOARD_BATTERY_CW2017      CellWise CW2017 fuel gauge over I2C
//   BOARD_CHARGER_SGM41562    SGM41562 charger on I2C: set up at boot, and
//                             asked whether the battery is charging
//   BOARD_SD_SPI              SD card on the display's SPI bus
//   BOARD_SD_SDMMC            SD card on the S3's own SD/MMC controller
//   BOARD_SD_SDMMC_4BIT       ... with all four data lines (else one)
//   BOARD_SD_POWER_SWITCH     the SD card's power goes through a switch (kSdPower)
//   BOARD_POWER_RAIL          a GPIO switches the panel/peripheral power (kPowerRail)
//   BOARD_POWER_LATCH         a GPIO must be held HIGH to stay powered (kPowerLatch)
//   BOARD_USB_SENSE_GPIO      USB presence read from a GPIO (else the USB serial port)
//   BOARD_BUILTIN_FONTS       reader fonts stored ready to use in the firmware
//                             (else unpacked into the "spiffs" partition)
//   BOARD_KEEP_VENDOR_NVS     never erase NVS: it holds the maker's settings
//
// (Settings' "Switch to app0/app1" and font-partition items are X4-only; the
// shared screen code checks the MICROREADER_* defines for that, see
// lib/microreader/screens/SettingsScreen.cpp.)

#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "sdkconfig.h"

#if defined(MICROREADER_X3) + defined(MICROREADER_X4C) + defined(MICROREADER_X4PRO) + defined(MICROREADER_PICCO) > 1
#error "Choose one board: MICROREADER_X3, MICROREADER_X4C, MICROREADER_X4PRO or MICROREADER_PICCO"
#endif
// The X4 Classic, X4 Pro and Picco are the ESP32-S3 boards, and need an S3 build.
#if defined(CONFIG_IDF_TARGET_ESP32S3) != \
    (defined(MICROREADER_X4C) || defined(MICROREADER_X4PRO) || defined(MICROREADER_PICCO))
#error "MICROREADER_X4C / _X4PRO / _PICCO go with an ESP32-S3 build (pio run -e esp32s3-...), and only there"
#endif

#if defined(MICROREADER_PICCO)
// ---------------------------------------------------------------------------
// Boox Picco (BOOX Tiles): ESP32-S3, 16 MB flash, 8 MB PSRAM (unused), a
// 3.97" 800x480 panel (SSD1677 with one of three glasses, or SSD2677; found
// at boot), a TMA525C touch panel, a warm/cool front light behind an I2C LED
// driver, and three keys: power, and two page keys on the side. Pins from
// the FreeInk SDK's PICCO profile (MIT), recovered there from the stock
// firmware — see THIRD_PARTY.md. Sami installs into the stock firmware's
// app slot and leaves Boox's bootloader, NVS and recovery app alone
// (picco_16MB.csv).
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_XTEINK_S3 0
#define BOARD_DISPLAY_PICCO 1
#define BOARD_BUTTONS_ADC 0
#define BOARD_BUTTONS_GPIO 1
#define BOARD_TOUCH_GT911 0
#define BOARD_TOUCH_TMA525C 1
#define BOARD_FRONTLIGHT_PWM 0
#define BOARD_FRONTLIGHT_I2C 1
#define BOARD_BATTERY_ADC 1
#define BOARD_BATTERY_BQ27220 0
#define BOARD_BATTERY_CW2017 0
#define BOARD_CHARGER_SGM41562 1
#define BOARD_SD_SPI 0
#define BOARD_SD_SDMMC 1
#define BOARD_SD_SDMMC_4BIT 1
#define BOARD_SD_POWER_SWITCH 0
#define BOARD_POWER_RAIL 1
#define BOARD_POWER_LATCH 1
#define BOARD_USB_SENSE_GPIO 0
#define BOARD_BUILTIN_FONTS 1
#define BOARD_KEEP_VENDOR_NVS 1

namespace board {
inline constexpr const char* kName = "Boox Picco";

// Display (write-only SPI; the panel is identified by bit-banging, epd_picco.h).
inline constexpr gpio_num_t kEpdSclk = GPIO_NUM_48;
inline constexpr gpio_num_t kEpdMosi = GPIO_NUM_47;
inline constexpr gpio_num_t kEpdCs = GPIO_NUM_18;
inline constexpr gpio_num_t kEpdDc = GPIO_NUM_17;
inline constexpr gpio_num_t kEpdRst = GPIO_NUM_16;
inline constexpr gpio_num_t kEpdBusy = GPIO_NUM_15;
inline constexpr gpio_num_t kSpiMiso = GPIO_NUM_NC;
inline constexpr spi_host_device_t kEpdSpiHost = SPI2_HOST;
inline constexpr int kEpdSpiHz = 20 * 1000 * 1000;  // the stock firmware's clock

// Power: GPIO0 switches the panel and SD card (active LOW) and is turned off
// through deep sleep, with the panel's RESET held LOW; GPIO4 must stay HIGH
// (the stock firmware drives it at boot and holds it through sleep).
inline constexpr gpio_num_t kPowerRail = GPIO_NUM_0;
inline constexpr int kPowerRailOnLevel = 0;
inline constexpr bool kPowerRailOnInSleep = false;
inline constexpr int kEpdRstSleepLevel = 0;
inline constexpr gpio_num_t kPowerLatch = GPIO_NUM_4;

// SD card: 4-bit SD/MMC on the rail above (no separate power switch).
inline constexpr int kSdWidth = 4;
inline constexpr gpio_num_t kSdClk = GPIO_NUM_41;
inline constexpr gpio_num_t kSdCmd = GPIO_NUM_42;
inline constexpr gpio_num_t kSdD0 = GPIO_NUM_40;
inline constexpr gpio_num_t kSdD1 = GPIO_NUM_39;
inline constexpr gpio_num_t kSdD2 = GPIO_NUM_44;
inline constexpr gpio_num_t kSdD3 = GPIO_NUM_43;

// Keys: active LOW. The two side keys are Up (GPIO21) and Down (GPIO9), the
// power button GPIO2. Back, Confirm, Left and Right come from the touch
// panel (see touch.h). (GPIO5 and the slide switch on GPIO6 are not used.)
inline constexpr gpio_num_t kBtnBack = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnConfirm = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnLeft = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnRight = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnUp = GPIO_NUM_21;
inline constexpr gpio_num_t kBtnDown = GPIO_NUM_9;
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_2;

// Shared I2C bus: touch (0x24), SGM41562 charger (0x03), front light LED
// driver (0x38), RTC (0x51), motion sensor (0x6A).
inline constexpr gpio_num_t kI2cSda = GPIO_NUM_7;
inline constexpr gpio_num_t kI2cScl = GPIO_NUM_8;
inline constexpr uint8_t kChargerAddr = 0x03;
inline constexpr uint8_t kLightAddr = 0x38;

// TMA525C touch: RST and INT (LOW when a report is waiting). It reports
// portrait coordinates (0..480 x 0..800); see touch.h for the turn into
// panel coordinates.
inline constexpr gpio_num_t kTouchInt = GPIO_NUM_11;
inline constexpr gpio_num_t kTouchRst = GPIO_NUM_10;
inline constexpr gpio_num_t kTouchSleepPulldown = GPIO_NUM_12;  // pulled down in sleep, as stock does
inline constexpr uint8_t kTouchAddr = 0x24;

// Battery voltage through a x2 divider on GPIO1 (ADC1 channel 0).
inline constexpr int kBatteryAdcChannel = 0;
}  // namespace board

#elif defined(MICROREADER_X4PRO)
// ---------------------------------------------------------------------------
// Xteink X4 Pro: ESP32-S3, 16 MB flash, 8 MB PSRAM, the X4's 800x480 glass
// (SSD1677, UC8179 or UC8279, found at boot), a GT911 touch panel with a
// touch Home key, and a warm/cool front light. Only two page buttons and a
// power button. Pins from the FreeInk SDK's XTEINK_X4_PRO profile (MIT;
// checked on hardware there) — see THIRD_PARTY.md.
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_XTEINK_S3 1
#define BOARD_BUTTONS_ADC 0
#define BOARD_BUTTONS_GPIO 1
#define BOARD_TOUCH_GT911 1
#define BOARD_FRONTLIGHT_PWM 1
#define BOARD_BATTERY_ADC 0
#define BOARD_BATTERY_BQ27220 0
#define BOARD_BATTERY_CW2017 1
#define BOARD_SD_SPI 0
#define BOARD_SD_SDMMC 1
#define BOARD_SD_POWER_SWITCH 1
#define BOARD_USB_SENSE_GPIO 0
#define BOARD_BUILTIN_FONTS 1
#define BOARD_POWER_RAIL 1
#define BOARD_KEEP_VENDOR_NVS 1

namespace board {
inline constexpr const char* kName = "Xteink X4 Pro";

inline constexpr gpio_num_t kEpdSclk = GPIO_NUM_12;
inline constexpr gpio_num_t kEpdMosi = GPIO_NUM_11;
inline constexpr gpio_num_t kEpdCs = GPIO_NUM_13;
inline constexpr gpio_num_t kEpdDc = GPIO_NUM_18;
inline constexpr gpio_num_t kEpdRst = GPIO_NUM_14;
inline constexpr gpio_num_t kEpdBusy = GPIO_NUM_6;
inline constexpr gpio_num_t kSpiMiso = GPIO_NUM_NC;
inline constexpr spi_host_device_t kEpdSpiHost = SPI2_HOST;
inline constexpr int kEpdSpiHz = 10 * 1000 * 1000;
// How the display controller is identified: two reads of its status and
// version registers that must agree (the X4 Pro's way), not the X4 Classic's
// single version read.
inline constexpr bool kPanelProbeTwoPass = true;
inline constexpr uint8_t kUc8279Pll = 0x0E;  // the X4 Pro programs the UC8279's PLL

// Master peripheral/panel power rail: HIGH while running and through sleep,
// with the panel's RESET held HIGH.
inline constexpr gpio_num_t kPowerRail = GPIO_NUM_1;
inline constexpr int kPowerRailOnLevel = 1;
inline constexpr bool kPowerRailOnInSleep = true;
inline constexpr int kEpdRstSleepLevel = 1;

// SD card: 1-bit SD/MMC. GPIO5 switches the card's power, active LOW.
inline constexpr int kSdWidth = 1;
inline constexpr gpio_num_t kSdClk = GPIO_NUM_41;
inline constexpr gpio_num_t kSdCmd = GPIO_NUM_42;
inline constexpr gpio_num_t kSdD0 = GPIO_NUM_40;
inline constexpr gpio_num_t kSdPower = GPIO_NUM_5;
inline constexpr int kSdPowerOnLevel = 0;

// Buttons: two page keys on the left and right edges (right = next page, as
// Up is on the X4) and the power button. Back, Confirm, Left and Right come
// from the touch panel (see touch.h); the touch Home key is Back.
inline constexpr gpio_num_t kBtnBack = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnConfirm = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnLeft = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnRight = GPIO_NUM_NC;
inline constexpr gpio_num_t kBtnUp = GPIO_NUM_7;    // right edge key
inline constexpr gpio_num_t kBtnDown = GPIO_NUM_0;  // left edge key (a boot strap pin; fine as a button)
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_3;

// Shared I2C bus: GT911 touch (0x5D, or 0x14), CW2017 gauge (0x63), RTC (0x51).
inline constexpr gpio_num_t kI2cSda = GPIO_NUM_39;
inline constexpr gpio_num_t kI2cScl = GPIO_NUM_38;
inline constexpr uint8_t kGaugeAddr = 0x63;

// GT911: INT selects the address at reset, then reports; power switch on
// GPIO2, active LOW. It reports portrait coordinates (0..480 x 0..800) that
// become panel coordinates by swapping the axes and flipping Y.
inline constexpr gpio_num_t kTouchInt = GPIO_NUM_10;
inline constexpr gpio_num_t kTouchRst = GPIO_NUM_4;
inline constexpr gpio_num_t kTouchPower = GPIO_NUM_2;
inline constexpr int kTouchPowerOnLevel = 0;
inline constexpr uint8_t kTouchAddr = 0x5D;
inline constexpr uint8_t kTouchAddrAlt = 0x14;

// Front light: cool on GPIO8, warm on GPIO9, PWM, active HIGH.
inline constexpr gpio_num_t kLightCool = GPIO_NUM_8;
inline constexpr gpio_num_t kLightWarm = GPIO_NUM_9;
}  // namespace board

#elif defined(MICROREADER_X4C)
// ---------------------------------------------------------------------------
// Xteink X4 Classic (X4 V2): ESP32-S3, 16 MB flash, 8 MB PSRAM, 800x480 panel
// with no touch and no front light. Pins from the FreeInk SDK's
// XTEINK_X4_CLASSIC profile (MIT; recovered from the stock firmware and
// checked on hardware there) — see THIRD_PARTY.md.
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_XTEINK_S3 1
#define BOARD_BUTTONS_ADC 0
#define BOARD_BUTTONS_GPIO 1
#define BOARD_TOUCH_GT911 0
#define BOARD_FRONTLIGHT_PWM 0
#define BOARD_BATTERY_ADC 0
#define BOARD_BATTERY_BQ27220 0
#define BOARD_BATTERY_CW2017 1
#define BOARD_SD_SPI 0
#define BOARD_SD_SDMMC 1
#define BOARD_SD_POWER_SWITCH 1
#define BOARD_USB_SENSE_GPIO 0
#define BOARD_BUILTIN_FONTS 1
#define BOARD_POWER_RAIL 1
#define BOARD_KEEP_VENDOR_NVS 1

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
// The controller is identified with a single version read, as the X4
// Classic's stock firmware does.
inline constexpr bool kPanelProbeTwoPass = false;
inline constexpr uint8_t kUc8279Pll = 0;  // the X4 Classic leaves the UC8279's PLL alone

// Master peripheral/panel power rail: HIGH while running, held HIGH through
// deep sleep (letting it drop turns the reader off instead of sleeping),
// with the panel's RESET held HIGH.
inline constexpr gpio_num_t kPowerRail = GPIO_NUM_1;
inline constexpr int kPowerRailOnLevel = 1;
inline constexpr bool kPowerRailOnInSleep = true;
inline constexpr int kEpdRstSleepLevel = 1;

// SD card: 1-bit SD/MMC. GPIO6 switches the card's power, active LOW.
inline constexpr int kSdWidth = 1;
inline constexpr gpio_num_t kSdClk = GPIO_NUM_41;
inline constexpr gpio_num_t kSdCmd = GPIO_NUM_42;
inline constexpr gpio_num_t kSdD0 = GPIO_NUM_40;
inline constexpr gpio_num_t kSdPower = GPIO_NUM_6;
inline constexpr int kSdPowerOnLevel = 0;

// Buttons: active LOW, internal pull-ups. Same roles as the X4's buttons:
// four bottom keys (Back, Confirm, Left, Right) and two side keys. The side
// keys sit on the left and right edges; the right one is Up (next page by
// default, as on the X4), the left one Down.
inline constexpr gpio_num_t kBtnBack = GPIO_NUM_9;
inline constexpr gpio_num_t kBtnConfirm = GPIO_NUM_8;
inline constexpr gpio_num_t kBtnLeft = GPIO_NUM_5;
inline constexpr gpio_num_t kBtnRight = GPIO_NUM_2;
inline constexpr gpio_num_t kBtnUp = GPIO_NUM_7;    // right edge key
inline constexpr gpio_num_t kBtnDown = GPIO_NUM_0;  // left edge key (a boot strap pin; fine as a button)
inline constexpr gpio_num_t kPowerButton = GPIO_NUM_3;

// CW2017 fuel gauge on the shared I2C bus (with the RTC at 0x51).
inline constexpr gpio_num_t kI2cSda = GPIO_NUM_39;
inline constexpr gpio_num_t kI2cScl = GPIO_NUM_38;
inline constexpr uint8_t kGaugeAddr = 0x63;
}  // namespace board

#elif defined(MICROREADER_X3)
// ---------------------------------------------------------------------------
// Xteink X3: ESP32-C3, 792x528 panel (UC8253 or UC8279, found at boot).
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 1
#define BOARD_DISPLAY_XTEINK_S3 0
#define BOARD_BUTTONS_ADC 1
#define BOARD_BUTTONS_GPIO 0
#define BOARD_TOUCH_GT911 0
#define BOARD_FRONTLIGHT_PWM 0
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

// BQ27220 fuel gauge on I2C: SDA = GPIO20, SCL = GPIO0.
inline constexpr gpio_num_t kI2cSda = GPIO_NUM_20;
inline constexpr gpio_num_t kI2cScl = GPIO_NUM_0;
inline constexpr uint8_t kGaugeAddr = 0x55;
}  // namespace board

#else
// ---------------------------------------------------------------------------
// Xteink X4: ESP32-C3, 800x480 SSD1677 panel.
// ---------------------------------------------------------------------------
#define BOARD_DISPLAY_X3_UC 0
#define BOARD_DISPLAY_XTEINK_S3 0
#define BOARD_BUTTONS_ADC 1
#define BOARD_BUTTONS_GPIO 0
#define BOARD_TOUCH_GT911 0
#define BOARD_FRONTLIGHT_PWM 0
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
inline constexpr int kBatteryAdcChannel = 0;
// USB presence: GPIO20 (U0RXD) reads HIGH while a cable is attached.
inline constexpr gpio_num_t kUsbSense = GPIO_NUM_20;
}  // namespace board
#endif

// Switches a profile doesn't mention are off.
#ifndef BOARD_DISPLAY_PICCO
#define BOARD_DISPLAY_PICCO 0
#endif
#ifndef BOARD_TOUCH_TMA525C
#define BOARD_TOUCH_TMA525C 0
#endif
#ifndef BOARD_FRONTLIGHT_I2C
#define BOARD_FRONTLIGHT_I2C 0
#endif
#ifndef BOARD_CHARGER_SGM41562
#define BOARD_CHARGER_SGM41562 0
#endif
#ifndef BOARD_SD_SDMMC_4BIT
#define BOARD_SD_SDMMC_4BIT 0
#endif
#ifndef BOARD_POWER_RAIL
#define BOARD_POWER_RAIL 0
#endif
#ifndef BOARD_POWER_LATCH
#define BOARD_POWER_LATCH 0
#endif
#ifndef BOARD_KEEP_VENDOR_NVS
#define BOARD_KEEP_VENDOR_NVS 0
#endif
