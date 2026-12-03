# Bme280: bme280 core (C99: chip ID, reset, calibration, forced mode, Bosch's integer
# compensation) precompiled; the Arduino adapter Bme280.cpp (TwoWire) is source.
LIB        = Bme280
CORE_SRC   = src/bme280_core.c
TEST_SRC   = tests/test_bme280.cpp
EXTRA_PKG  = LICENSE
EXTRA_CFLAGS = -Itests

# Extra targets on top of the shared make file: AVR boards (Uno/Nano/Pro Mini, Mega), with the
# avr-gcc 7.3 of Arduino AVR core 1.8.6. NO_AVR=1 skips them on a machine without avr-gcc.
ifneq ($(NO_AVR),1)
override TARGETS     = linux-x86_64 esp8266 esp32 atmega328p atmega2560
override MCU_TARGETS = esp8266 esp32 atmega328p atmega2560
endif
CC_atmega328p  = avr-gcc
AR_atmega328p  = avr-gcc-ar
FL_atmega328p  = -Os -mmcu=atmega328p
CC_atmega2560  = avr-gcc
AR_atmega2560  = avr-gcc-ar
FL_atmega2560  = -Os -mmcu=atmega2560
include ../../tools/mk/arduino-lib.mk

# Real firmware against the packaged zip: an Arduino Uno (arduino-cli + Arduino AVR core 1.8.6),
# or any other installed board with FQBN=..., e.g. FQBN=esp8266:esp8266:d1_mini.
FQBN ?= arduino:avr:uno
.PHONY: firmware-check
firmware-check: package
	rm -rf $(BUILD)/fw && mkdir -p $(BUILD)/fw/libraries
	cd $(BUILD)/fw/libraries && unzip -q ../../pkg/$(LIB)-$(VERSION)-arduino.zip
	arduino-cli compile -b $(FQBN) --libraries $(BUILD)/fw/libraries \
	  --build-path $(BUILD)/fw/out tests/firmware/FirmwareCheck
