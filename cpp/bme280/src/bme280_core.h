/*
 * SPDX-License-Identifier: MIT
 *
 * bme280_core - driver core for the Bosch BME280 (temperature, pressure, humidity), C99.
 * A BMP280 (same registers, no humidity) is detected and works too.
 *
 * The core knows the chip (chip ID, soft reset, calibration, forced mode, measurement time,
 * Bosch's integer compensation) but no hardware: the caller passes a bus with three callbacks
 * (register read, register write, delay). The Arduino adapter Bme280.h wires it to TwoWire.
 * No malloc. Floats only in the optional helpers at the end.
 *
 * Forced mode only: the sensor sleeps between readings, so it doesn't warm itself up. With one
 * reading a minute and 1x oversampling it draws about 0.1 uA on average and its self-heating
 * is far below its accuracy.
 */
#ifndef BME280_CORE_H
#define BME280_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BME280_VERSION "1.0.0"

#define BME280_ADDRESS_PRIMARY   0x76u /* SDO to GND (most breakout boards) */
#define BME280_ADDRESS_SECONDARY 0x77u /* SDO to VCC */
#define BME280_CHIP_ID_BME280    0x60u
#define BME280_CHIP_ID_BMP280    0x58u

#define BME280_CALIB_TP_LEN 26u /* 0x88..0xA1: temperature, pressure, H1 */
#define BME280_CALIB_H_LEN   7u /* 0xE1..0xE7: humidity (BME280 only) */

/* Errors (negative), 0 = success */
#define BME280_OK           0
#define BME280_E_BUS       -1 /* the bus callback failed (no ACK, short read) */
#define BME280_E_NOT_FOUND -2 /* no BME280/BMP280 at the address */
#define BME280_E_TIMEOUT   -3 /* the chip stayed busy */
#define BME280_E_NOT_INIT  -4 /* bme280_init() did not succeed */

typedef enum {
    BME280_OS_SKIP = 0, BME280_OS_X1 = 1, BME280_OS_X2 = 2,
    BME280_OS_X4 = 3, BME280_OS_X8 = 4, BME280_OS_X16 = 5
} bme280_oversampling;

typedef enum {
    BME280_FILTER_OFF = 0, BME280_FILTER_X2 = 1, BME280_FILTER_X4 = 2,
    BME280_FILTER_X8 = 3, BME280_FILTER_X16 = 4
} bme280_filter;

typedef struct {
    /* Read len bytes starting at register reg of the device at addr (I2C: write reg, repeated
     * start, read). Returns 0 on success, non-zero on a bus error. */
    int (*read)(void *ctx, uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len);
    /* Write one byte to register reg. Returns 0 on success. */
    int (*write)(void *ctx, uint8_t addr, uint8_t reg, uint8_t value);
    /* Wait at least ms milliseconds. */
    void (*delay_ms)(void *ctx, uint32_t ms);
    void *ctx;
} bme280_bus;

typedef struct {
    uint16_t T1;
    int16_t  T2, T3;
    uint16_t P1;
    int16_t  P2, P3, P4, P5, P6, P7, P8, P9;
    uint8_t  H1;
    int16_t  H2;
    uint8_t  H3;
    int16_t  H4, H5;
    int8_t   H6;
} bme280_calib;

typedef struct {
    int32_t adc_t, adc_p, adc_h; /* raw 20/20/16 bit values of the burst read at 0xF7 */
} bme280_raw;

/* One compensated reading in fixed point (exact, no floats). */
typedef struct {
    int32_t  temperature;  /* 0.01 degC */
    uint32_t pressure;     /* Pa as Q24.8 (divide by 256); 0 = not measured */
    uint32_t humidity;     /* %RH as Q22.10 (divide by 1024) */
    uint8_t  has_pressure; /* 0 when pressure oversampling is SKIP */
    uint8_t  has_humidity; /* 0 on a BMP280 or with humidity oversampling SKIP */
} bme280_reading;

typedef struct {
    bme280_bus          bus;
    uint8_t             address; /* 0 = not found */
    uint8_t             chip_id;
    bme280_calib        calib;
    bme280_oversampling osrs_t, osrs_p, osrs_h;
    bme280_filter       filter;
} bme280_dev;

/* Finds the sensor (address 0: try 0x76, then 0x77), soft-resets it, reads its calibration and
 * leaves it asleep with the sampling below. Default sampling: 1x everywhere, filter off -
 * Bosch's "weather monitoring" setting for one reading a minute. Returns BME280_OK or an error. */
int bme280_init(bme280_dev *dev, const bme280_bus *bus, uint8_t address);

/* Changes the sampling; written to the chip at once (it must be asleep, which forced mode
 * guarantees between readings). Returns BME280_OK, or a bus error. */
int bme280_set_sampling(bme280_dev *dev, bme280_oversampling t, bme280_oversampling p,
                        bme280_oversampling h, bme280_filter filter);

/* Triggers one forced-mode measurement, waits for it and compensates it. On an error call
 * bme280_init() again (e.g. after a loose wire). */
int bme280_read(bme280_dev *dev, bme280_reading *out);

int bme280_has_humidity(const bme280_dev *dev); /* 1 for a BME280, 0 for a BMP280 or none */

/* Maximum measurement time for the sampling, datasheet 9.1, in microseconds. */
uint32_t bme280_measurement_time_us(const bme280_dev *dev);

/* --- pure functions, exposed for tests and custom buses ------------------------------------- */

/* tp: bytes read from 0x88..0xA1; h: bytes read from 0xE1..0xE7, or NULL for a BMP280. */
bme280_calib bme280_parse_calib(const uint8_t tp[BME280_CALIB_TP_LEN], const uint8_t *h);
bme280_raw   bme280_parse_raw(const uint8_t data[8]);

/* Bosch's integer formulas (BME280 datasheet 4.2.3 / 8.2). t_fine links the three. */
int32_t  bme280_compensate_t(const bme280_calib *c, int32_t adc_t, int32_t *t_fine); /* 0.01 degC */
uint32_t bme280_compensate_p(const bme280_calib *c, int32_t adc_p, int32_t t_fine);  /* Q24.8 Pa, 0 on bad calib */
uint32_t bme280_compensate_h(const bme280_calib *c, int32_t adc_h, int32_t t_fine);  /* Q22.10 %RH, 0..100 % */

/* --- float helpers ---------------------------------------------------------------------------- */

/* Barometric formula: altitude in m from pressure and sea-level pressure (hPa). */
float bme280_altitude(float pressure_hpa, float sea_level_hpa);
/* Inverse: sea-level pressure (hPa) from the pressure measured at a known altitude (m). */
float bme280_sea_level(float pressure_hpa, float altitude_m);

#ifdef __cplusplus
}
#endif

#endif /* BME280_CORE_H */
