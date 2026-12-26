#pragma once
#include <Arduino.h>
#include <SPI.h>
#include "driver/spi_master.h"  // spi_host_device_t (VSPI_HOST/FSPI_HOST)

// Wiring-guide pins (override from platformio.ini). Never rely on the core's
// default SPI pins: they differ from the wiring guide on both boards.
#ifndef SF_SPI_SCK
#if defined(BOARD_ESP32_C3)
#define SF_SPI_SCK 8
#define SF_SPI_MISO 9
#define SF_SPI_MOSI 10
#else
#define SF_SPI_SCK 18
#define SF_SPI_MISO 19
#define SF_SPI_MOSI 23
#endif
#endif

// Single shared SPI bus for CC1101 + nRF24. Both modules hang off the same
// SCK/MOSI/MISO lines with independent CS pins; transactions are bracketed
// with beginTransaction/endTransaction per access so the two drivers can
// never corrupt each other's bus state. (Previously each driver allocated
// its own SPIClass for the same host — calling begin() twice on one host
// reconfigures pins and breaks the other radio.)
inline SPIClass& sharedSpi() {
#if defined(BOARD_ESP32_C3)
  static SPIClass spi(FSPI);  // Arduino bus number, not the IDF spi_host enum
#else
  static SPIClass spi(VSPI);
#endif
  return spi;
}
