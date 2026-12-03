// SPDX-License-Identifier: MIT
// A fake BME280/BMP280 on a fake I2C bus for the host tests: register file, soft reset with a
// busy "NVM copy", forced mode that stays busy for a few polls and then returns to sleep, a log
// of every register write, and switches to make the bus fail.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

#include "bme280_core.h"

struct FakeBme280 {
  uint8_t address = BME280_ADDRESS_PRIMARY;
  uint8_t regs[256] = {};
  bool present = true;
  int busyPolls = 2;           // status reads that still show "measuring" after a trigger
  int pending = 0;
  int failReadAt = -1;         // n-th read fails (0-based), -1 = never
  int failWriteAt = -1;
  int reads = 0, writes = 0;
  uint32_t sleptMs = 0;
  int forcedTriggers = 0;
  struct Write { uint8_t reg, value; };
  std::vector<Write> log;

  explicit FakeBme280(uint8_t chipId = BME280_CHIP_ID_BME280) { regs[0xD0] = chipId; }

  void setRaw(int32_t adcT, int32_t adcP, int32_t adcH) {
    raw[0] = static_cast<uint8_t>(adcP >> 12); raw[1] = static_cast<uint8_t>(adcP >> 4);
    raw[2] = static_cast<uint8_t>((adcP & 0x0F) << 4);
    raw[3] = static_cast<uint8_t>(adcT >> 12); raw[4] = static_cast<uint8_t>(adcT >> 4);
    raw[5] = static_cast<uint8_t>((adcT & 0x0F) << 4);
    raw[6] = static_cast<uint8_t>(adcH >> 8); raw[7] = static_cast<uint8_t>(adcH);
  }
  void setCalib(const uint8_t tp[BME280_CALIB_TP_LEN], const uint8_t h[BME280_CALIB_H_LEN]) {
    std::memcpy(regs + 0x88, tp, BME280_CALIB_TP_LEN);
    std::memcpy(regs + 0xE1, h, BME280_CALIB_H_LEN);
  }

  bme280_bus bus() { return bme280_bus{&FakeBme280::rd, &FakeBme280::wr, &FakeBme280::sleep, this}; }

 private:
  uint8_t raw[8] = {};

  static int rd(void* ctx, uint8_t addr, uint8_t reg, uint8_t* buf, uint8_t len) {
    auto* f = static_cast<FakeBme280*>(ctx);
    if (f->failReadAt == f->reads++) return 1;
    if (!f->present || addr != f->address) return 1;  // no ACK
    for (uint8_t i = 0; i < len; ++i) {
      uint8_t r = static_cast<uint8_t>(reg + i);
      if (r == 0xF3) {  // status
        uint8_t s = 0;
        if (f->pending > 0) { s |= 0x08; --f->pending; }
        buf[i] = s;
      } else {
        buf[i] = f->regs[r];
      }
    }
    return 0;
  }
  static int wr(void* ctx, uint8_t addr, uint8_t reg, uint8_t value) {
    auto* f = static_cast<FakeBme280*>(ctx);
    if (f->failWriteAt == f->writes++) return 1;
    if (!f->present || addr != f->address) return 1;
    f->log.push_back({reg, value});
    if (reg == 0xE0 && value == 0xB6) {  // soft reset: control registers back to 0
      f->regs[0xF2] = f->regs[0xF4] = f->regs[0xF5] = 0;
      return 0;
    }
    f->regs[reg] = value;
    if (reg == 0xF4 && (value & 0x03) == 0x01) {  // forced mode: measure, then sleep again
      ++f->forcedTriggers;
      f->pending = f->busyPolls;
      std::memcpy(f->regs + 0xF7, f->raw, 8);
      f->regs[0xF4] = value & static_cast<uint8_t>(~0x03);
    }
    return 0;
  }
  static void sleep(void* ctx, uint32_t ms) { static_cast<FakeBme280*>(ctx)->sleptMs += ms; }
};
