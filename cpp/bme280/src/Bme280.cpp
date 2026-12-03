// SPDX-License-Identifier: MIT
#ifdef ARDUINO
#include "Bme280.h"

#include <math.h>

namespace bme280 {

int Bme280::busRead(void* ctx, uint8_t addr, uint8_t reg, uint8_t* buf, uint8_t len) {
  TwoWire& w = *static_cast<TwoWire*>(ctx);
  w.beginTransmission(addr);
  w.write(reg);
  if (w.endTransmission(false) != 0) return 1;  // repeated start
  if (w.requestFrom(addr, len) != len) return 1;
  for (uint8_t i = 0; i < len; ++i) buf[i] = static_cast<uint8_t>(w.read());
  return 0;
}

int Bme280::busWrite(void* ctx, uint8_t addr, uint8_t reg, uint8_t value) {
  TwoWire& w = *static_cast<TwoWire*>(ctx);
  w.beginTransmission(addr);
  w.write(reg);
  w.write(value);
  return w.endTransmission() == 0 ? 0 : 1;
}

void Bme280::busDelay(void*, uint32_t ms) { delay(ms); }

bool Bme280::begin(uint8_t address) {
  const bme280_bus bus = {busRead, busWrite, busDelay, &wire_};
  lastError_ = bme280_init(&dev_, &bus, address);
  // keep the chosen sampling across a re-begin (e.g. after a loose wire)
  if (lastError_ == BME280_OK &&
      (t_ != BME280_OS_X1 || p_ != BME280_OS_X1 || h_ != BME280_OS_X1 || f_ != BME280_FILTER_OFF))
    lastError_ = bme280_set_sampling(&dev_, t_, p_, h_, f_);
  return lastError_ == BME280_OK;
}

bool Bme280::setSampling(Oversampling temperature, Oversampling pressure, Oversampling humidity, Filter filter) {
  t_ = static_cast<bme280_oversampling>(temperature);
  p_ = static_cast<bme280_oversampling>(pressure);
  h_ = static_cast<bme280_oversampling>(humidity);
  f_ = static_cast<bme280_filter>(filter);
  lastError_ = bme280_set_sampling(&dev_, t_, p_, h_, f_);
  return lastError_ == BME280_OK;
}

bool Bme280::read(Reading& out) {
  bme280_reading r;
  lastError_ = bme280_read(&dev_, &r);
  if (lastError_ != BME280_OK) {
    out = Reading{NAN, NAN, NAN};
    return false;
  }
  out.temperature = r.temperature / 100.0f;
  out.pressure = r.has_pressure ? r.pressure / 25600.0f : NAN;  // Pa*256 -> hPa
  out.humidity = r.has_humidity ? r.humidity / 1024.0f : NAN;
  return true;
}

}  // namespace bme280

#endif  // ARDUINO
