# Changelog

## 1.0.0

- First release: BME280 and BMP280 on I2C (0x76, then 0x77), forced mode only, sampling and IIR filter
  settable, Bosch's integer compensation (tested against the datasheet example and the floating-point
  reference formulas), sea-level pressure and altitude helpers.
- C99 core without Arduino headers, precompiled for ESP8266, ESP32, ATmega328P and ATmega2560;
  Arduino adapter `bme280::Bme280` on TwoWire as source.
- Host tests against a fake chip: init and address fallback, BMP280 detection, register order of a
  forced measurement, no normal mode ever, bus errors, a stuck chip.
