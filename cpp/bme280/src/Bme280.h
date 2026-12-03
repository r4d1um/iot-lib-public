// SPDX-License-Identifier: MIT
//
// Arduino adapter for the bme280 core: a Bosch BME280 (or BMP280) on TwoWire, forced mode.
//
//   #include <Wire.h>
//   #include <Bme280.h>
//   bme280::Bme280 bme;            // uses Wire
//   Wire.begin();  bme.begin();    // finds it at 0x76 or 0x77
//   bme280::Reading r;  if (bme.read(r)) Serial.println(r.temperature);
#pragma once
#ifdef ARDUINO

#include <Arduino.h>
#include <Wire.h>

#include "bme280_core.h"

namespace bme280 {

enum class Oversampling : uint8_t { Skip = 0, X1 = 1, X2 = 2, X4 = 3, X8 = 4, X16 = 5 };
enum class Filter : uint8_t { Off = 0, X2 = 1, X4 = 2, X8 = 3, X16 = 4 };

struct Reading {
  float temperature;  // degC
  float pressure;     // hPa at the sensor (station pressure), NAN if not measured
  float humidity;     // %RH, NAN on a BMP280
};

class Bme280 {
 public:
  static constexpr uint8_t ADDRESS_PRIMARY = BME280_ADDRESS_PRIMARY;
  static constexpr uint8_t ADDRESS_SECONDARY = BME280_ADDRESS_SECONDARY;

  explicit Bme280(TwoWire& wire = Wire) : wire_(wire) {}

  // Finds the sensor (address 0 = try 0x76, then 0x77), resets it and reads its calibration.
  // Call Wire.begin() first. Returns false if none answers.
  bool begin(uint8_t address = 0);

  // Default: 1x oversampling everywhere, filter off (Bosch: weather monitoring, 1 reading/min).
  bool setSampling(Oversampling temperature, Oversampling pressure, Oversampling humidity, Filter filter);

  // One forced-mode measurement (blocks for ~10 ms at 1x). False on an error: call begin() again.
  bool read(Reading& out);

  bool found() const { return dev_.address != 0; }
  bool hasHumidity() const { return bme280_has_humidity(&dev_) != 0; }
  uint8_t address() const { return dev_.address; }
  uint8_t chipId() const { return dev_.chip_id; }
  int lastError() const { return lastError_; }  // BME280_OK / BME280_E_*
  const ::bme280_dev& core() const { return dev_; }

  static float altitude(float pressureHpa, float seaLevelHpa = 1013.25f) {
    return bme280_altitude(pressureHpa, seaLevelHpa);
  }
  static float seaLevelPressure(float pressureHpa, float altitudeM) {
    return bme280_sea_level(pressureHpa, altitudeM);
  }

 private:
  static int busRead(void* ctx, uint8_t addr, uint8_t reg, uint8_t* buf, uint8_t len);
  static int busWrite(void* ctx, uint8_t addr, uint8_t reg, uint8_t value);
  static void busDelay(void* ctx, uint32_t ms);

  TwoWire& wire_;
  ::bme280_dev dev_{};
  int lastError_ = BME280_E_NOT_INIT;
  bme280_oversampling t_ = BME280_OS_X1, p_ = BME280_OS_X1, h_ = BME280_OS_X1;
  bme280_filter f_ = BME280_FILTER_OFF;
};

}  // namespace bme280

#endif  // ARDUINO
