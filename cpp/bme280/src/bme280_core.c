/* SPDX-License-Identifier: MIT */
#include "bme280_core.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define REG_CALIB_TP  0x88u
#define REG_CHIP_ID   0xD0u
#define REG_RESET     0xE0u
#define REG_CALIB_H   0xE1u
#define REG_CTRL_HUM  0xF2u
#define REG_STATUS    0xF3u
#define REG_CTRL_MEAS 0xF4u
#define REG_CONFIG    0xF5u
#define REG_DATA      0xF7u /* press_msb .. hum_lsb */

#define RESET_WORD       0xB6u
#define STATUS_MEASURING 0x08u
#define STATUS_IM_UPDATE 0x01u
#define MODE_FORCED      0x01u
#define POLL_LIMIT       50u /* status polls, 1 ms apart */

static int rd(bme280_dev *d, uint8_t reg, uint8_t *buf, uint8_t len)
{
    return d->bus.read(d->bus.ctx, d->address, reg, buf, len) ? BME280_E_BUS : BME280_OK;
}

static int wr(bme280_dev *d, uint8_t reg, uint8_t value)
{
    return d->bus.write(d->bus.ctx, d->address, reg, value) ? BME280_E_BUS : BME280_OK;
}

static void wait_ms(bme280_dev *d, uint32_t ms) { d->bus.delay_ms(d->bus.ctx, ms); }

/* Polls the status register until (status & mask) == 0. */
static int wait_clear(bme280_dev *d, uint8_t mask)
{
    unsigned i;
    for (i = 0; i < POLL_LIMIT; ++i) {
        uint8_t status = 0;
        if (rd(d, REG_STATUS, &status, 1)) return BME280_E_BUS;
        if (!(status & mask)) return BME280_OK;
        wait_ms(d, 1);
    }
    return BME280_E_TIMEOUT;
}

static int probe(bme280_dev *d, uint8_t address)
{
    uint8_t id = 0;
    uint8_t tp[BME280_CALIB_TP_LEN];
    uint8_t h[BME280_CALIB_H_LEN];
    int err;

    d->address = address;
    d->chip_id = 0;
    if (rd(d, REG_CHIP_ID, &id, 1)) goto not_found;
    if (id != BME280_CHIP_ID_BME280 && id != BME280_CHIP_ID_BMP280) goto not_found;
    d->chip_id = id;

    /* soft reset, then wait until the calibration data has been copied to the registers */
    if ((err = wr(d, REG_RESET, RESET_WORD)) != 0) goto fail;
    wait_ms(d, 3);
    if ((err = wait_clear(d, STATUS_IM_UPDATE)) != 0) goto fail;

    if ((err = rd(d, REG_CALIB_TP, tp, sizeof tp)) != 0) goto fail;
    if (id == BME280_CHIP_ID_BME280 && (err = rd(d, REG_CALIB_H, h, sizeof h)) != 0) goto fail;
    d->calib = bme280_parse_calib(tp, id == BME280_CHIP_ID_BME280 ? h : NULL);

    if ((err = bme280_set_sampling(d, d->osrs_t, d->osrs_p, d->osrs_h, d->filter)) != 0) goto fail;
    return BME280_OK;

not_found:
    d->address = 0;
    d->chip_id = 0;
    return BME280_E_NOT_FOUND;
fail:
    d->address = 0;
    d->chip_id = 0;
    return err;
}

int bme280_init(bme280_dev *dev, const bme280_bus *bus, uint8_t address)
{
    memset(dev, 0, sizeof *dev);
    dev->bus = *bus;
    dev->osrs_t = BME280_OS_X1;
    dev->osrs_p = BME280_OS_X1;
    dev->osrs_h = BME280_OS_X1;
    dev->filter = BME280_FILTER_OFF;
    if (address) return probe(dev, address);
    if (probe(dev, BME280_ADDRESS_PRIMARY) == BME280_OK) return BME280_OK;
    return probe(dev, BME280_ADDRESS_SECONDARY);
}

int bme280_set_sampling(bme280_dev *dev, bme280_oversampling t, bme280_oversampling p,
                        bme280_oversampling h, bme280_filter filter)
{
    int err;
    dev->osrs_t = t;
    dev->osrs_p = p;
    dev->osrs_h = h;
    dev->filter = filter;
    if (!dev->address) return BME280_OK;
    /* sleep mode; config may only be written in sleep mode */
    if ((err = wr(dev, REG_CTRL_MEAS, 0x00)) != 0) return err;
    return wr(dev, REG_CONFIG, (uint8_t)((unsigned)filter << 2));
}

int bme280_has_humidity(const bme280_dev *dev) { return dev->address && dev->chip_id == BME280_CHIP_ID_BME280; }

static uint32_t factor(bme280_oversampling o)
{
    static const uint8_t f[] = {0, 1, 2, 4, 8, 16};
    return (unsigned)o < sizeof f ? f[o] : 16u;
}

uint32_t bme280_measurement_time_us(const bme280_dev *dev)
{
    uint32_t t = 1250u + 2300u * factor(dev->osrs_t);
    if (dev->osrs_p != BME280_OS_SKIP) t += 2300u * factor(dev->osrs_p) + 575u;
    if (bme280_has_humidity(dev) && dev->osrs_h != BME280_OS_SKIP) t += 2300u * factor(dev->osrs_h) + 575u;
    return t;
}

int bme280_read(bme280_dev *dev, bme280_reading *out)
{
    uint8_t data[8] = {0};
    bme280_raw raw;
    int32_t t_fine = 0;
    int hum = bme280_has_humidity(dev);
    int err;

    memset(out, 0, sizeof *out);
    if (!dev->address) return BME280_E_NOT_INIT;

    /* ctrl_hum takes effect only after the following write to ctrl_meas */
    if (hum && (err = wr(dev, REG_CTRL_HUM, (uint8_t)dev->osrs_h)) != 0) return err;
    err = wr(dev, REG_CTRL_MEAS,
             (uint8_t)(((unsigned)dev->osrs_t << 5) | ((unsigned)dev->osrs_p << 2) | MODE_FORCED));
    if (err) return err;

    wait_ms(dev, (bme280_measurement_time_us(dev) + 999u) / 1000u);
    if ((err = wait_clear(dev, STATUS_MEASURING)) != 0) return err;
    if ((err = rd(dev, REG_DATA, data, hum ? 8 : 6)) != 0) return err;

    raw = bme280_parse_raw(data);
    out->temperature = bme280_compensate_t(&dev->calib, raw.adc_t, &t_fine);
    if (dev->osrs_p != BME280_OS_SKIP) {
        out->pressure = bme280_compensate_p(&dev->calib, raw.adc_p, t_fine);
        out->has_pressure = out->pressure != 0;
    }
    if (hum && dev->osrs_h != BME280_OS_SKIP) {
        out->humidity = bme280_compensate_h(&dev->calib, raw.adc_h, t_fine);
        out->has_humidity = 1;
    }
    return BME280_OK;
}

/* --- pure functions --------------------------------------------------------------------------- */

static uint16_t u16le(const uint8_t *p) { return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8)); }
static int16_t  s16le(const uint8_t *p) { return (int16_t)u16le(p); }

bme280_calib bme280_parse_calib(const uint8_t tp[BME280_CALIB_TP_LEN], const uint8_t *h)
{
    bme280_calib c;
    memset(&c, 0, sizeof c);
    c.T1 = u16le(tp + 0);
    c.T2 = s16le(tp + 2);
    c.T3 = s16le(tp + 4);
    c.P1 = u16le(tp + 6);
    c.P2 = s16le(tp + 8);
    c.P3 = s16le(tp + 10);
    c.P4 = s16le(tp + 12);
    c.P5 = s16le(tp + 14);
    c.P6 = s16le(tp + 16);
    c.P7 = s16le(tp + 18);
    c.P8 = s16le(tp + 20);
    c.P9 = s16le(tp + 22);
    /* tp[24] (0xA0) is reserved */
    c.H1 = tp[25]; /* 0xA1 */
    if (h) {
        /* 0xE1..0xE7; H4 and H5 are 12-bit signed values sharing register 0xE5 */
        c.H2 = s16le(h + 0);
        c.H3 = h[2];
        c.H4 = (int16_t)((int8_t)h[3] * 16 | (h[4] & 0x0F));
        c.H5 = (int16_t)((int8_t)h[5] * 16 | (h[4] >> 4));
        c.H6 = (int8_t)h[6];
    }
    return c;
}

bme280_raw bme280_parse_raw(const uint8_t d[8])
{
    bme280_raw s;
    s.adc_p = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
    s.adc_t = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);
    s.adc_h = ((int32_t)d[6] << 8) | d[7];
    return s;
}

int32_t bme280_compensate_t(const bme280_calib *c, int32_t adc_t, int32_t *t_fine)
{
    int32_t var1 = (((adc_t >> 3) - ((int32_t)c->T1 * 2)) * (int32_t)c->T2) >> 11;
    int32_t d = (adc_t >> 4) - (int32_t)c->T1;
    int32_t var2 = (((d * d) >> 12) * (int32_t)c->T3) >> 14;
    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) >> 8;
}

/* Multiplications instead of left shifts: shifting a negative value left is undefined. */
uint32_t bme280_compensate_p(const bme280_calib *c, int32_t adc_p, int32_t t_fine)
{
    int64_t var1 = (int64_t)t_fine - 128000;
    int64_t var2 = var1 * var1 * c->P6;
    int64_t p;
    var2 += var1 * c->P5 * ((int64_t)1 << 17);
    var2 += (int64_t)c->P4 * ((int64_t)1 << 35);
    var1 = ((var1 * var1 * c->P3) >> 8) + (var1 * c->P2 * ((int64_t)1 << 12));
    var1 = ((((int64_t)1 << 47) + var1) * (int64_t)c->P1) >> 33;
    if (var1 == 0) return 0; /* no division by zero */

    p = 1048576 - adc_p;
    p = ((p * ((int64_t)1 << 31)) - var2) * 3125 / var1;
    var1 = ((int64_t)c->P9 * (p >> 13) * (p >> 13)) >> 25;
    var2 = ((int64_t)c->P8 * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (int64_t)c->P7 * 16;
    return (uint32_t)p;
}

uint32_t bme280_compensate_h(const bme280_calib *c, int32_t adc_h, int32_t t_fine)
{
    int32_t v = t_fine - 76800;
    int32_t a = ((adc_h * 16384) - ((int32_t)c->H4 * 1048576) - ((int32_t)c->H5 * v) + 16384) >> 15;
    int32_t b = (((((v * (int32_t)c->H6) >> 10) * (((v * (int32_t)c->H3) >> 11) + 32768)) >> 10) + 2097152) *
                    (int32_t)c->H2 + 8192;
    v = a * (b >> 14);
    v -= ((((v >> 15) * (v >> 15)) >> 7) * (int32_t)c->H1) >> 4;
    if (v < 0) v = 0;
    if (v > 419430400) v = 419430400;
    return (uint32_t)(v >> 12);
}

float bme280_altitude(float pressure_hpa, float sea_level_hpa)
{
    return 44330.0f * (1.0f - powf(pressure_hpa / sea_level_hpa, 0.1903f));
}

float bme280_sea_level(float pressure_hpa, float altitude_m)
{
    return pressure_hpa / powf(1.0f - altitude_m / 44330.0f, 5.255f);
}
