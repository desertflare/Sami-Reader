#pragma once

#include <sys/time.h>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "board.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/adc_types.h"
#include "microreader/Input.h"
#include "microreader/Runtime.h"

// Battery level, by board (board.h):
//   X4: voltage through a x2 divider on GPIO0 = ADC1 channel 0.
//   X3: a BQ27220 fuel gauge reports the state of charge over I2C.
//   X4 Classic: a CW2017 fuel gauge over I2C. It reports a percentage once
//     the stock firmware has given it the battery's profile; until then
//     the cell voltage it measures is turned into a percentage like the X4's.
//   Picco: voltage through a x2 divider on GPIO1 = ADC1 channel 0, turned
//     into a percentage with the stock firmware's tables for its
//     high-voltage cell (one while charging, one on battery; the SGM41562
//     charger says which).

#include "i2c_bus.h"
#include "picco_i2c.h"

#if BOARD_BATTERY_ADC
#define BATTERY_ADC_CHANNEL static_cast<adc_channel_t>(board::kBatteryAdcChannel)
#else
#define BATTERY_ADC_CHANNEL ADC_CHANNEL_0  // not read on this board
#endif

class Esp32Runtime final : public microreader::IRuntime {
 public:
  explicit Esp32Runtime(uint32_t frame_time_ms, adc_oneshot_unit_handle_t adc_handle)
      : frame_time_ms_(frame_time_ms), frame_start_ms_(0), adc1_handle_(adc_handle) {
#if BOARD_BATTERY_ADC
    init_battery_adc();  // X3: GPIO0 is the fuel gauge's I2C clock, not an ADC pin
#endif
  }

  ~Esp32Runtime() override {
    if (adc_cali_handle_) {
      adc_cali_delete_scheme_curve_fitting(adc_cali_handle_);
    }
  }

  bool should_continue() const override {
    return true;
  }

  uint32_t frame_time_ms() const override {
    return frame_time_ms_;
  }

  void wait_next_frame() override {
    const uint32_t now = millis();
    if (frame_start_ms_ != 0) {
      const uint32_t elapsed = now - frame_start_ms_;
      if (elapsed < frame_time_ms_)
        vTaskDelay(pdMS_TO_TICKS(frame_time_ms_ - elapsed));
      else
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    frame_start_ms_ = millis();
  }

  std::optional<uint8_t> battery_percentage() const override {
#if BOARD_BATTERY_BQ27220
    return bq27220_percentage_();
#elif BOARD_BATTERY_CW2017
    return cw2017_percentage_();
#else
    return adc_percentage_();
#endif
  }

#if BOARD_BATTERY_BQ27220
  std::optional<uint8_t> bq27220_percentage_() const {
    // The gauge keeps its own reading; polling more than every few seconds
    // only adds I2C traffic.
    const uint32_t now = millis();
    if (last_pct_.has_value() && now - last_gauge_poll_ms_ < 5000)
      return last_pct_;
    if (!gauge_ && !init_gauge_())
      return last_pct_;
    uint8_t reg = 0x2C;  // StateOfCharge(), 16-bit little endian, percent
    uint8_t raw[2] = {};
    if (i2c_master_transmit_receive(gauge_, &reg, 1, raw, 2, 50) != ESP_OK)
      return last_pct_;
    const uint16_t soc = static_cast<uint16_t>(raw[0] | (raw[1] << 8));
    if (soc > 100)
      return last_pct_;
    last_gauge_poll_ms_ = now;
    last_pct_ = static_cast<uint8_t>(soc);
    return last_pct_;
  }
#endif

#if BOARD_BATTERY_CW2017
  std::optional<uint8_t> cw2017_percentage_() const {
    const uint32_t now = millis();
    if (last_pct_.has_value() && now - last_gauge_poll_ms_ < 5000)
      return last_pct_;
    if (!gauge_ && !init_gauge_())
      return last_pct_;
    // The gauge's own percentage, when it is running with a battery profile
    // (MODE 0x08 = 0, VERSION 0x00 = 0x0D/0x0F, profile flag = bit 7 of 0x0B).
    uint8_t mode = 0xFF, version = 0, config = 0, soc = 0xFF;
    if (cw2017_read_(0x08, mode) && cw2017_read_(0x00, version) && cw2017_read_(0x0B, config) &&
        cw2017_read_(0x04, soc) && mode == 0x00 && (version & 0xFD) == 0x0D && (config & 0x80) && soc <= 100) {
      last_gauge_poll_ms_ = now;
      last_pct_ = soc;
      return last_pct_;
    }
    // Otherwise estimate from the cell voltage: VCELL is 14 bits over
    // 0x02/0x03, about 0.3125 mV per step.
    uint8_t hi = 0, lo = 0;
    if (!cw2017_read_(0x02, hi) || !cw2017_read_(0x03, lo))
      return last_pct_;
    const uint32_t raw14 = static_cast<uint32_t>((hi & 0x3F) << 8) | lo;
    const uint32_t mv = (raw14 * 5 + 8) >> 4;
    if (mv < 2500 || mv > 4500)
      return last_pct_;  // not a believable cell voltage
    last_gauge_poll_ms_ = now;
    const int new_pct = lipo_percent_(mv / 1000.0);
    if (!last_pct_.has_value() || std::abs(new_pct - static_cast<int>(last_pct_.value())) >= kHysteresisPercent)
      last_pct_ = static_cast<uint8_t>(new_pct);
    return last_pct_;
  }

  bool cw2017_read_(uint8_t reg, uint8_t& out) const {
    return i2c_master_transmit_receive(gauge_, &reg, 1, &out, 1, 50) == ESP_OK;
  }
#endif

#if BOARD_BATTERY_BQ27220 || BOARD_BATTERY_CW2017
  bool init_gauge_() const {
    gauge_ = board_i2c::add_device(board::kGaugeAddr);
    return gauge_ != nullptr;
  }
#endif

  std::optional<uint8_t> adc_percentage_() const {
    if (!adc1_handle_)
      return std::nullopt;

    int adc_raw = 0;
#if BOARD_CHARGER_SGM41562
    // Picco: the middle of three readings, which drops a lone spike.
    int r[3] = {};
    for (int& v : r)
      if (adc_oneshot_read(adc1_handle_, BATTERY_ADC_CHANNEL, &v) != ESP_OK)
        return std::nullopt;
    std::sort(r, r + 3);
    adc_raw = r[1];
#else
    if (adc_oneshot_read(adc1_handle_, BATTERY_ADC_CHANNEL, &adc_raw) != ESP_OK) {
      return std::nullopt;
    }
#endif

    int voltage_mv = 0;
    if (adc_cali_handle_) {
      adc_cali_raw_to_voltage(adc_cali_handle_, adc_raw, &voltage_mv);
    } else {
      // Fallback or handle differently if uncalibrated
      voltage_mv = adc_raw;
    }

    float millivolts = voltage_mv * 2.0f;  // Voltage divider multiplier

#if !BOARD_CHARGER_SGM41562
    double volts = millivolts / 1000.0;
#endif

    // Hysteresis: only update the displayed value when the new reading differs
    // by more than kHysteresisPercent from the last displayed value.  This
    // prevents voltage noise causing the indicator to flicker between adjacent
    // percentages when switching screens.
#if BOARD_CHARGER_SGM41562
    bool known = false;
    const bool charging = picco_i2c::charging(known);
    const int new_pct = picco_percent_(static_cast<int>(millivolts), known && charging);
#else
    const int new_pct = lipo_percent_(volts);
#endif
    if (!last_pct_.has_value() || std::abs(new_pct - static_cast<int>(last_pct_.value())) >= kHysteresisPercent) {
      last_pct_ = static_cast<uint8_t>(new_pct);
    }
    return last_pct_;
  }

#if BOARD_CHARGER_SGM41562
  // Picco: the stock firmware's tables, battery mV at 100%, 95%, ... 0%
  // (via the FreeInk SDK), interpolated in between. The charging table
  // repeats its top value; that step spans 90..100%.
  static int picco_percent_(int mv, bool charging) {
    static constexpr int kCharging[21] = {4305, 4305, 4300, 4290, 4235, 4187, 4124, 4078, 4045, 4013, 3984,
                                          3961, 3941, 3923, 3906, 3894, 3876, 3840, 3805, 3760, 3500};
    static constexpr int kOnBattery[21] = {4305, 4229, 4171, 4118, 4065, 4019, 3955, 3915, 3876, 3841, 3812,
                                           3786, 3764, 3745, 3730, 3717, 3697, 3667, 3636, 3565, 3300};
    const int* t = charging ? kCharging : kOnBattery;
    if (mv <= t[20])
      return 0;
    if (mv >= t[0])
      return 100;
    for (int i = 1; i <= 20; ++i) {
      if (mv < t[i])
        continue;
      const int hi = t[i - 1], lo = t[i];
      const int span = hi == t[0] ? 5 * i : 5;
      return 100 - 5 * i + (hi > lo ? span * (mv - lo) / (hi - lo) : span);
    }
    return 0;
  }
#endif

  // Battery percentage from the cell voltage (polynomial from LiPo samples).
  static int lipo_percent_(double volts) {
    double y = -144.9390 * volts * volts * volts + 1655.8629 * volts * volts - 6158.8520 * volts + 7501.3202;

    // Clamp to [0,100] and round
    y = std::max(y, 0.0);
    y = std::min(y, 100.0);
    y = std::round(y);
    return static_cast<int>(y);
  }

  void yield() override {
    vTaskDelay(1);  // 1 tick (10ms at 100Hz); pdMS_TO_TICKS(1) rounds to 0
  }

  // Clocks for Reading Stats. The system clock holds LOCAL wall time (no TZ
  // configured). ESP-IDF keeps it running through deep sleep; after a cold
  // power-on it restarts at 1970 and Application restores the last saved value.
  uint32_t monotonic_ms() const override {
    return millis();
  }
  int64_t local_time() const override {
    return static_cast<int64_t>(time(nullptr));
  }
  bool set_local_time(int64_t seconds) override {
    struct timeval tv = {};
    tv.tv_sec = static_cast<time_t>(seconds);
    return settimeofday(&tv, nullptr) == 0;
  }

 private:
#if BOARD_BATTERY_BQ27220 || BOARD_BATTERY_CW2017
  mutable i2c_master_dev_handle_t gauge_ = nullptr;
  mutable uint32_t last_gauge_poll_ms_ = 0;
#endif

  void init_battery_adc() {
    // ADC1 channel 0: GPIO0 on the X4 (ESP32-C3), GPIO1 on the Picco
    // (ESP32-S3).
#if BOARD_BUTTONS_GPIO
    // The Picco's keys are plain GPIOs, so ADC1 isn't open yet.
    if (!adc1_handle_) {
      adc_oneshot_unit_init_cfg_t unit_cfg{};
      unit_cfg.unit_id = ADC_UNIT_1;
      if (adc_oneshot_new_unit(&unit_cfg, &adc1_handle_) != ESP_OK) {
        adc1_handle_ = nullptr;
        return;
      }
    }
#endif
    adc_oneshot_chan_cfg_t config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_oneshot_config_channel(adc1_handle_, BATTERY_ADC_CHANNEL, &config) != ESP_OK) {
      return;
    }

    adc_cali_curve_fitting_config_t cali_config = {
        .unit_id = ADC_UNIT_1,
        .chan = BATTERY_ADC_CHANNEL,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cali_config, &adc_cali_handle_) != ESP_OK) {
      adc_cali_handle_ = nullptr;
    }
  }

  static uint32_t millis() {
    return (uint32_t)(esp_timer_get_time() / 1000);
  }

  // Only update the displayed battery percentage when the reading has moved
  // at least this many percentage points away from the last displayed value.
  static constexpr int kHysteresisPercent = 3;

  uint32_t frame_time_ms_;
  uint32_t frame_start_ms_;
  adc_oneshot_unit_handle_t adc1_handle_ = nullptr;
  adc_cali_handle_t adc_cali_handle_ = nullptr;
  mutable std::optional<uint8_t> last_pct_;
};
