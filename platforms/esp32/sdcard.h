#pragma once
// SD-card support for microreader2.
// X4 / X3:       SPI SD card (SPI2_HOST shares the bus with the e-ink display).
// X4 Classic:    1-bit SD/MMC on the ESP32-S3's own SD controller.
// In QEMU_BUILD: FAT filesystem on internal flash (wear-levelling), mounted
//                at /sdcard so all existing paths work unchanged.

#include <cstdio>

#include "board.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"

#define SD_MOUNT "/sdcard"
#define SD_MAX_FILES 4

static const char* kSdTag = "sd";

#ifdef QEMU_BUILD
// -----------------------------------------------------------------------
// QEMU: mount a FAT partition stored in the internal SPI flash.
// The partition label "fat" must exist in the partition table.
// -----------------------------------------------------------------------
#include "wear_levelling.h"

static wl_handle_t s_wl_handle = WL_INVALID_HANDLE;

inline bool sd_init() {
  esp_vfs_fat_mount_config_t mnt{};
  mnt.format_if_mount_failed = true;  // format on first boot (blank flash)
  mnt.max_files = SD_MAX_FILES;
  mnt.allocation_unit_size = 0;  // let the driver choose

  esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(SD_MOUNT, "fat", &mnt, &s_wl_handle);
  if (err != ESP_OK) {
    ESP_LOGE(kSdTag, "flash FAT mount failed: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(kSdTag, "flash FAT mounted at %s", SD_MOUNT);
  return true;
}

inline bool sd_mounted() {
  return s_wl_handle != WL_INVALID_HANDLE;
}

#elif BOARD_SD_SDMMC
// -----------------------------------------------------------------------
// X4 Classic / X4 Pro: 1-bit SD/MMC. The card ignores SPI mode on these
// boards. Its power switch (active LOW) is cycled before mounting, as the
// stock firmware does: off for 80 ms, on, 120 ms to settle.
// Picco: 4-bit SD/MMC, powered by the main rail (already on, and feeding the
// display too, so not cycled). The deep-sleep path holds its pins LOW; they
// are let go first.
// -----------------------------------------------------------------------
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

static sdmmc_card_t* sd_card_ = nullptr;

inline void sd_power_cycle_() {
#if BOARD_SD_POWER_SWITCH
  constexpr int kOn = board::kSdPowerOnLevel;
  gpio_set_direction(board::kSdPower, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kSdPower, !kOn);
  gpio_hold_dis(board::kSdPower);  // the deep-sleep path holds it off
  gpio_set_level(board::kSdPower, !kOn);
  vTaskDelay(pdMS_TO_TICKS(80));
  gpio_set_level(board::kSdPower, kOn);
  vTaskDelay(pdMS_TO_TICKS(120));
#else
  for (gpio_num_t pin : {board::kSdClk, board::kSdCmd, board::kSdD0, board::kSdD1, board::kSdD2, board::kSdD3})
    gpio_hold_dis(pin);
#endif
}

inline bool sd_init() {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_1;
  host.max_freq_khz = SDMMC_FREQ_DEFAULT;  // 20 MHz

  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = board::kSdWidth;
  slot.clk = board::kSdClk;
  slot.cmd = board::kSdCmd;
  slot.d0 = board::kSdD0;
#if BOARD_SD_SDMMC_4BIT
  slot.d1 = board::kSdD1;
  slot.d2 = board::kSdD2;
  slot.d3 = board::kSdD3;
#endif
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

  esp_vfs_fat_mount_config_t mnt{};
  mnt.format_if_mount_failed = false;
  mnt.max_files = SD_MAX_FILES;
  mnt.allocation_unit_size = 8 * 1024;

  esp_err_t err = ESP_FAIL;
  for (int attempt = 0; attempt < 2 && err != ESP_OK; ++attempt) {
    sd_power_cycle_();
    err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mnt, &sd_card_);
    if (err != ESP_OK) {
      ESP_LOGE(kSdTag, "mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
      sd_card_ = nullptr;
    }
  }
  if (err != ESP_OK)
    return false;

  float mb = (float)sd_card_->csd.capacity * sd_card_->csd.sector_size / (1024.0f * 1024.0f);
  ESP_LOGI(kSdTag, "SD mounted at %s (%.0f MB, SD/MMC %d-bit)", SD_MOUNT, mb, board::kSdWidth);
  return true;
}

inline bool sd_mounted() {
  return sd_card_ != nullptr;
}

#else  // BOARD_SD_SPI
// -----------------------------------------------------------------------
// X4 / X3: SPI SD card.
// -----------------------------------------------------------------------
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#define SD_CS board::kSdCs
static sdmmc_card_t* sd_card_ = nullptr;

inline bool sd_init() {
#if BOARD_SD_POWER_SWITCH
  // The X3's SD card is behind a power switch (the X4 powers it directly).
  // It must be on before the card is mounted and stay on afterwards. Drive it
  // on BEFORE releasing any hold left over from the last deep sleep, so the
  // rail never glitches.
  gpio_set_direction(board::kSdPower, GPIO_MODE_OUTPUT);
  gpio_set_level(board::kSdPower, board::kSdPowerOnLevel);
  gpio_hold_dis(board::kSdPower);
  gpio_set_level(board::kSdPower, board::kSdPowerOnLevel);
  vTaskDelay(pdMS_TO_TICKS(10));  // let the card power up
#endif
  // CS pin: default-high so the SD card stays deselected until we talk to it.
  gpio_set_direction(SD_CS, GPIO_MODE_OUTPUT);
  gpio_set_level(SD_CS, 1);

  sdspi_device_config_t dev_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev_cfg.gpio_cs = SD_CS;
  dev_cfg.host_id = board::kEpdSpiHost;

  sdspi_dev_handle_t handle{};
  esp_err_t err = sdspi_host_init_device(&dev_cfg, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(kSdTag, "sdspi_host_init_device: %s", esp_err_to_name(err));
    return false;
  }

  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = handle;
  host.max_freq_khz = 20000;  // 20 MHz — reliable for most SD cards

  esp_vfs_fat_mount_config_t mnt{};
  mnt.format_if_mount_failed = false;
  mnt.max_files = SD_MAX_FILES;
  mnt.allocation_unit_size = 8 * 1024;

  err = esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &dev_cfg, &mnt, &sd_card_);
  if (err != ESP_OK) {
    ESP_LOGE(kSdTag, "mount failed: %s", esp_err_to_name(err));
    return false;
  }

  float mb = (float)sd_card_->csd.capacity * sd_card_->csd.sector_size / (1024.0f * 1024.0f);
  ESP_LOGI(kSdTag, "SD mounted at %s (%.0f MB)", SD_MOUNT, mb);
  return true;
}

inline bool sd_mounted() {
  return sd_card_ != nullptr;
}

#endif  // QEMU_BUILD
