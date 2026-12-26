#pragma once
#include <Arduino.h>
#include <SPI.h>
#include "driver/spi_master.h"  // spi_host_device_t (VSPI_HOST/FSPI_HOST)

// Single shared SPI bus for CC1101 + nRF24. Both modules hang off the same
// SCK/MOSI/MISO lines with independent CS pins; transactions are bracketed
// with beginTransaction/endTransaction per access so the two drivers can
// never corrupt each other's bus state. (Previously each driver allocated
// its own SPIClass for the same host — calling begin() twice on one host
// reconfigures pins and breaks the other radio.)
inline SPIClass& sharedSpi() {
#if defined(BOARD_ESP32_C3)
  static SPIClass spi(SPI2_HOST);  // C3 FSPI host (IDF 5.x name)
#else
  static SPIClass spi(VSPI_HOST);
#endif
  return spi;
}
