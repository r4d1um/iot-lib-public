// SPDX-License-Identifier: MIT
// Link check (make firmware-check): the adapter, sampling and helpers against the packaged library.
#include <Wire.h>
#include <Bme280.h>

bme280::Bme280 bme(Wire);

void setup() {
  Serial.begin(115200);
  Wire.begin();
  bme.begin();
  bme.setSampling(bme280::Oversampling::X1, bme280::Oversampling::X1, bme280::Oversampling::X1,
                  bme280::Filter::Off);
  bme280::Reading r;
  if (bme.read(r)) {
    Serial.println(bme280::Bme280::seaLevelPressure(r.pressure, 430.0f));
    Serial.println(bme280::Bme280::altitude(r.pressure));
  }
  Serial.println(bme.lastError());
}

void loop() {}
