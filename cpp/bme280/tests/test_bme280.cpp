// SPDX-License-Identifier: MIT
// Host tests (make test): compensation against the datasheet and the float reference formulas,
// and the driver against a fake chip (tests/fake_bme280.h).
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "bme280_core.h"
#include "fake_bme280.h"

using Calibration = bme280_calib;
static const unsigned CALIB_TP_LEN = BME280_CALIB_TP_LEN, CALIB_H_LEN = BME280_CALIB_H_LEN;

static int failures = 0;

#define CHECK_NEAR(actual, expected, tol)                                                   \
  do {                                                                                      \
    double a_ = (actual), e_ = (expected);                                                  \
    if (!(std::fabs(a_ - e_) <= (tol))) {                                                   \
      std::printf("FAIL %s:%d  %s = %.6f, expected %.6f (+-%g)\n", __FILE__, __LINE__,     \
                  #actual, a_, e_, (double)(tol));                                          \
      ++failures;                                                                           \
    }                                                                                       \
  } while (0)

// --- Floating-point reference formulas (datasheet section 8.1) -------------
static double refTemperature(const Calibration& c, int32_t adcT, double& tFine) {
  double var1 = (adcT / 16384.0 - c.T1 / 1024.0) * c.T2;
  double d = adcT / 131072.0 - c.T1 / 8192.0;
  double var2 = d * d * c.T3;
  tFine = var1 + var2;
  return (var1 + var2) / 5120.0;
}

static double refPressure(const Calibration& c, int32_t adcP, double tFine) {
  double var1 = tFine / 2.0 - 64000.0;
  double var2 = var1 * var1 * c.P6 / 32768.0;
  var2 = var2 + var1 * c.P5 * 2.0;
  var2 = var2 / 4.0 + c.P4 * 65536.0;
  var1 = (c.P3 * var1 * var1 / 524288.0 + c.P2 * var1) / 524288.0;
  var1 = (1.0 + var1 / 32768.0) * c.P1;
  if (var1 == 0.0) return 0;
  double p = 1048576.0 - adcP;
  p = (p - var2 / 4096.0) * 6250.0 / var1;
  var1 = c.P9 * p * p / 2147483648.0;
  var2 = p * c.P8 / 32768.0;
  return p + (var1 + var2 + c.P7) / 16.0;
}

static double refHumidity(const Calibration& c, int32_t adcH, double tFine) {
  double h = tFine - 76800.0;
  h = (adcH - (c.H4 * 64.0 + c.H5 / 16384.0 * h)) *
      (c.H2 / 65536.0 * (1.0 + c.H6 / 67108864.0 * h * (1.0 + c.H3 / 67108864.0 * h)));
  h = h * (1.0 - c.H1 * h / 524288.0);
  return h > 100.0 ? 100.0 : (h < 0.0 ? 0.0 : h);
}

// --- Helpers -----------------------------------------------------------------
static void put16(uint8_t* p, int v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }

// Encodes a calibration the way the chip stores it, so parseCalibration is tested too.
static void encode(const Calibration& c, uint8_t* tp, uint8_t* h) {
  put16(tp + 0, c.T1);  put16(tp + 2, c.T2);  put16(tp + 4, c.T3);
  put16(tp + 6, c.P1);  put16(tp + 8, c.P2);  put16(tp + 10, c.P3);
  put16(tp + 12, c.P4); put16(tp + 14, c.P5); put16(tp + 16, c.P6);
  put16(tp + 18, c.P7); put16(tp + 20, c.P8); put16(tp + 22, c.P9);
  tp[25] = c.H1;
  put16(h + 0, c.H2);
  h[2] = c.H3;
  h[3] = (c.H4 >> 4) & 0xFF;
  h[4] = static_cast<uint8_t>((c.H4 & 0x0F) | ((c.H5 & 0x0F) << 4));
  h[5] = (c.H5 >> 4) & 0xFF;
  h[6] = static_cast<uint8_t>(c.H6);
}

static Calibration roundTrip(const Calibration& c) {
  uint8_t tp[CALIB_TP_LEN] = {}, h[CALIB_H_LEN] = {};
  encode(c, tp, h);
  return bme280_parse_calib(tp, h);
}

// --- Tests -------------------------------------------------------------------

// Worked example from the Bosch BMP280 datasheet (same T/P formulas as the BME280).
static void testDatasheetExample() {
  Calibration c{};
  c.T1 = 27504; c.T2 = 26435; c.T3 = -1000;
  c.P1 = 36477; c.P2 = -10685; c.P3 = 3024; c.P4 = 2855; c.P5 = 140;
  c.P6 = -7; c.P7 = 15500; c.P8 = -14600; c.P9 = 6000;

  int32_t tFine;
  int32_t t = bme280_compensate_t(&c, 519888, &tFine);
  CHECK_NEAR(t, 2508, 0);           // 25.08 degC
  CHECK_NEAR(tFine, 128422, 0);
  // Exact 64-bit integer result (checked with arbitrary-precision math); the
  // datasheet's floating-point version gives 100653.27 Pa.
  CHECK_NEAR(bme280_compensate_p(&c, 415148, tFine), 25767233, 0);
  CHECK_NEAR(bme280_compensate_p(&c, 415148, tFine) / 256.0, 100653.27, 0.05);
}

static void testCalibrationParsing() {
  Calibration c{};
  c.T1 = 28485; c.T2 = 26735; c.T3 = 50;
  c.P1 = 36738; c.P2 = -10635; c.P3 = 3024; c.P4 = 6980; c.P5 = -4;
  c.P6 = -7; c.P7 = 9900; c.P8 = -10230; c.P9 = 4285;
  c.H1 = 75; c.H2 = 362; c.H3 = 0; c.H4 = 313; c.H5 = 50; c.H6 = 30;

  Calibration p = roundTrip(c);
  CHECK_NEAR(p.T1, c.T1, 0); CHECK_NEAR(p.T2, c.T2, 0); CHECK_NEAR(p.P2, c.P2, 0);
  CHECK_NEAR(p.P9, c.P9, 0); CHECK_NEAR(p.H1, c.H1, 0); CHECK_NEAR(p.H2, c.H2, 0);
  CHECK_NEAR(p.H4, c.H4, 0); CHECK_NEAR(p.H5, c.H5, 0); CHECK_NEAR(p.H6, c.H6, 0);

  // The 12-bit H4/H5 halves share register 0xE5 and can be negative.
  c.H4 = -300; c.H5 = -1234; c.H6 = -5;
  p = roundTrip(c);
  CHECK_NEAR(p.H4, -300, 0); CHECK_NEAR(p.H5, -1234, 0); CHECK_NEAR(p.H6, -5, 0);

  // BMP280: no humidity block
  uint8_t tp[CALIB_TP_LEN] = {};
  Calibration b = bme280_parse_calib(tp, nullptr);
  CHECK_NEAR(b.H2, 0, 0);
}

static void testSampleParsing() {
  // press 0x65 0x5A 0xC0, temp 0x7E 0xED 0x00, hum 0x6D 0x3E
  const uint8_t d[8] = {0x65, 0x5A, 0xC0, 0x7E, 0xED, 0x00, 0x6D, 0x3E};
  bme280_raw s = bme280_parse_raw(d);
  CHECK_NEAR(s.adc_p, 0x655AC, 0);
  CHECK_NEAR(s.adc_t, 0x7EED0, 0);
  CHECK_NEAR(s.adc_h, 0x6D3E, 0);
}

// Integer formulas vs. floating-point reference over the sensor's range.
static void testAgainstReference() {
  Calibration c{};
  c.T1 = 28485; c.T2 = 26735; c.T3 = 50;
  c.P1 = 36738; c.P2 = -10635; c.P3 = 3024; c.P4 = 6980; c.P5 = -4;
  c.P6 = -7; c.P7 = 9900; c.P8 = -10230; c.P9 = 4285;
  c.H1 = 75; c.H2 = 362; c.H3 = 0; c.H4 = 313; c.H5 = 50; c.H6 = 30;
  c = roundTrip(c);

  int checked = 0;
  double maxT = 0, maxP = 0, maxH = 0;
  for (int32_t adcT = 420000; adcT <= 600000; adcT += 6000) {
    int32_t tFine;
    double refFine;
    double t = bme280_compensate_t(&c, adcT, &tFine) / 100.0;
    double tr = refTemperature(c, adcT, refFine);
    maxT = std::fmax(maxT, std::fabs(t - tr));
    CHECK_NEAR(t, tr, 0.01);
    if (t < -40 || t > 85) continue;  // outside the specified range

    for (int32_t adcP = 230000; adcP <= 450000; adcP += 11000) {
      double p = bme280_compensate_p(&c, adcP, tFine) / 256.0;
      double pr = refPressure(c, adcP, refFine);
      if (pr < 30000 || pr > 110000) continue;  // 300..1100 hPa
      maxP = std::fmax(maxP, std::fabs(p - pr));
      CHECK_NEAR(p, pr, 1.0);
      ++checked;
    }
    for (int32_t adcH = 15000; adcH <= 45000; adcH += 1500) {
      double h = bme280_compensate_h(&c, adcH, tFine) / 1024.0;
      double hr = refHumidity(c, adcH, refFine);
      maxH = std::fmax(maxH, std::fabs(h - hr));
      CHECK_NEAR(h, hr, 0.05);
      ++checked;
    }
  }
  std::printf("reference comparison: %d points, max diff T %.4f C, P %.3f Pa, H %.4f %%\n",
              checked, maxT, maxP, maxH);
}

static void testInvalidCalibration() {
  Calibration c{};  // all zero, e.g. a failed read
  int32_t tFine;
  bme280_compensate_t(&c, 500000, &tFine);
  CHECK_NEAR(bme280_compensate_p(&c, 400000, tFine), 0, 0);  // no division by zero
}

static void testAltitude() {
  CHECK_NEAR(bme280_altitude(1013.25f, 1013.25f), 0.0, 0.01);
  CHECK_NEAR(bme280_altitude(898.75f, 1013.25f), 1000.0, 5.0);  // standard atmosphere
  CHECK_NEAR(bme280_sea_level(bme280_altitude(950.0f, 1020.0f) > 0 ? 950.0f : 0,
                                  bme280_altitude(950.0f, 1020.0f)), 1020.0, 0.5);
}


// --- driver against the fake chip -------------------------------------------

static FakeBme280 datasheetChip(uint8_t chipId = BME280_CHIP_ID_BME280) {
  FakeBme280 f(chipId);
  Calibration c{};
  c.T1 = 27504; c.T2 = 26435; c.T3 = -1000;
  c.P1 = 36477; c.P2 = -10685; c.P3 = 3024; c.P4 = 2855; c.P5 = 140;
  c.P6 = -7; c.P7 = 15500; c.P8 = -14600; c.P9 = 6000;
  c.H1 = 75; c.H2 = 362; c.H3 = 0; c.H4 = 313; c.H5 = 50; c.H6 = 30;
  uint8_t tp[CALIB_TP_LEN] = {}, h[CALIB_H_LEN] = {};
  encode(c, tp, h);
  f.setCalib(tp, h);
  f.setRaw(519888, 415148, 30000);
  return f;
}

static bool modeBitsNormal(const FakeBme280& f) {
  for (auto& w : f.log) if (w.reg == 0xF4 && (w.value & 0x03) == 0x03) return true;
  return false;
}

static void testInitAndForcedRead() {
  FakeBme280 f = datasheetChip();
  bme280_bus bus = f.bus();
  bme280_dev dev;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_OK, 0);
  CHECK_NEAR(dev.address, 0x76, 0);
  CHECK_NEAR(bme280_has_humidity(&dev), 1, 0);
  // init: reset first, then sleep mode and config written (sensor asleep until the first read)
  CHECK_NEAR(f.log.at(0).reg, 0xE0, 0);
  CHECK_NEAR(f.regs[0xF4], 0x00, 0);
  CHECK_NEAR(bme280_measurement_time_us(&dev), 9300, 0);

  f.log.clear();
  f.sleptMs = 0;
  bme280_reading r;
  CHECK_NEAR(bme280_read(&dev, &r), BME280_OK, 0);
  CHECK_NEAR(f.forcedTriggers, 1, 0);
  // ctrl_hum before ctrl_meas (it only takes effect with the following ctrl_meas write)
  CHECK_NEAR(f.log.at(0).reg, 0xF2, 0);
  CHECK_NEAR(f.log.at(0).value, 0x01, 0);
  CHECK_NEAR(f.log.at(1).reg, 0xF4, 0);
  CHECK_NEAR(f.log.at(1).value, 0x25, 0);  // osrs_t 1, osrs_p 1, forced
  CHECK_NEAR(f.sleptMs >= 10, 1, 0);        // waited the 9.3 ms measurement time
  CHECK_NEAR(r.temperature, 2508, 0);
  CHECK_NEAR(r.pressure, 25767233, 0);
  CHECK_NEAR(r.has_pressure, 1, 0);
  CHECK_NEAR(r.has_humidity, 1, 0);
  CHECK_NEAR(r.humidity > 0 && r.humidity <= 100 * 1024, 1, 0);

  // 60 readings: always forced mode, never normal mode (no self-heating between readings)
  for (int i = 0; i < 60; ++i) CHECK_NEAR(bme280_read(&dev, &r), BME280_OK, 0);
  CHECK_NEAR(f.forcedTriggers, 61, 0);
  CHECK_NEAR(modeBitsNormal(f), 0, 0);
  CHECK_NEAR(f.regs[0xF4] & 0x03, 0, 0);  // asleep again
}

static void testSecondaryAddressAndMissing() {
  FakeBme280 f = datasheetChip();
  f.address = BME280_ADDRESS_SECONDARY;
  bme280_bus bus = f.bus();
  bme280_dev dev;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_OK, 0);
  CHECK_NEAR(dev.address, 0x77, 0);

  f.present = false;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_E_NOT_FOUND, 0);
  CHECK_NEAR(dev.address, 0, 0);
  bme280_reading r;
  CHECK_NEAR(bme280_read(&dev, &r), BME280_E_NOT_INIT, 0);

  FakeBme280 other(0x55);  // something else answers at 0x76
  bus = other.bus();
  CHECK_NEAR(bme280_init(&dev, &bus, 0x76), BME280_E_NOT_FOUND, 0);
}

static void testBmp280() {
  FakeBme280 f = datasheetChip(BME280_CHIP_ID_BMP280);
  bme280_bus bus = f.bus();
  bme280_dev dev;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_OK, 0);
  CHECK_NEAR(bme280_has_humidity(&dev), 0, 0);
  CHECK_NEAR(bme280_measurement_time_us(&dev), 6425, 0);
  bme280_reading r;
  CHECK_NEAR(bme280_read(&dev, &r), BME280_OK, 0);
  CHECK_NEAR(r.has_humidity, 0, 0);
  CHECK_NEAR(r.temperature, 2508, 0);
  for (auto& w : f.log) CHECK_NEAR(w.reg == 0xF2, 0, 0);  // no ctrl_hum on a BMP280
}

static void testErrors() {
  FakeBme280 f = datasheetChip();
  bme280_bus bus = f.bus();
  bme280_dev dev;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_OK, 0);
  bme280_reading r;
  f.failReadAt = f.reads + 1;  // the status poll after the trigger fails
  CHECK_NEAR(bme280_read(&dev, &r), BME280_E_BUS, 0);
  f.failWriteAt = f.writes;    // the trigger fails
  CHECK_NEAR(bme280_read(&dev, &r), BME280_E_BUS, 0);
  f.busyPolls = 1000;          // stuck chip
  CHECK_NEAR(bme280_read(&dev, &r), BME280_E_TIMEOUT, 0);
  f.busyPolls = 2;
  CHECK_NEAR(bme280_read(&dev, &r), BME280_OK, 0);  // recovers without a re-init
}

static void testSampling() {
  FakeBme280 f = datasheetChip();
  bme280_bus bus = f.bus();
  bme280_dev dev;
  CHECK_NEAR(bme280_init(&dev, &bus, 0), BME280_OK, 0);
  CHECK_NEAR(bme280_set_sampling(&dev, BME280_OS_X2, BME280_OS_X16, BME280_OS_SKIP, BME280_FILTER_X4), BME280_OK, 0);
  CHECK_NEAR(f.regs[0xF5], 0x08, 0);
  bme280_reading r;
  CHECK_NEAR(bme280_read(&dev, &r), BME280_OK, 0);
  CHECK_NEAR(f.regs[0xF4], (2 << 5) | (5 << 2), 0);
  CHECK_NEAR(r.has_humidity, 0, 0);
  CHECK_NEAR(bme280_measurement_time_us(&dev), 1250 + 2 * 2300 + 16 * 2300 + 575, 0);
}

int main() {
  testDatasheetExample();
  testCalibrationParsing();
  testSampleParsing();
  testAgainstReference();
  testInvalidCalibration();
  testAltitude();
  testInitAndForcedRead();
  testSecondaryAddressAndMissing();
  testBmp280();
  testErrors();
  testSampling();
  if (failures) {
    std::printf("%d check(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("all bme280 tests passed\n");
  return EXIT_SUCCESS;
}
