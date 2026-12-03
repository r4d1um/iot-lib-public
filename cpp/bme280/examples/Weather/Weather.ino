// SPDX-License-Identifier: MIT
// One reading a minute in forced mode, printed on the serial console.
// Wiring: VIN -> 3V3, GND -> GND, SCL -> SCL, SDA -> SDA (ESP8266 D1 mini: SCL D1, SDA D2).
#include <Wire.h>
#include <Bme280.h>

bme280::Bme280 bme;

void setup() {
  Serial.begin(115200);
  Wire.begin();
  if (!bme.begin()) Serial.println("no BME280/BMP280 at 0x76 or 0x77");
}

void loop() {
  bme280::Reading r;
  if (bme.read(r)) {
    Serial.print(r.temperature, 2);
    Serial.print(" C  ");
    Serial.print(r.humidity, 1);  // nan on a BMP280
    Serial.print(" %RH  ");
    Serial.print(r.pressure, 2);
    Serial.println(" hPa");
  } else {
    Serial.println("read failed, looking for the sensor again");
    bme.begin();
  }
  delay(60000);
}
