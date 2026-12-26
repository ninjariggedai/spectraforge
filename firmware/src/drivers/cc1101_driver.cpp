#include "cc1101_driver.h"

// CC1101 register map (subset used here) — see TI SWRS061.
#define CC1101_IOCFG2   0x00
#define CC1101_IOCFG1   0x01
#define CC1101_IOCFG0   0x02
#define CC1101_SYNC1    0x04
#define CC1101_SYNC0    0x05
#define CC1101_PKTLEN   0x06
#define CC1101_PKTCTRL1 0x07
#define CC1101_PKTCTRL0 0x08
#define CC1101_FREQ2    0x0D
#define CC1101_FREQ1    0x0E
#define CC1101_FREQ0    0x0F
#define CC1101_MDMCFG4  0x10
#define CC1101_MDMCFG3  0x11
#define CC1101_MDMCFG2  0x12
#define CC1101_MDMCFG1  0x13
#define CC1101_MDMCFG0  0x14
#define CC1101_DEVIATN  0x15
#define CC1101_MCSM1    0x17
#define CC1101_MCSM0    0x18
#define CC1101_FOCCFG   0x19
#define CC1101_AGCCTRL2 0x1B
#define CC1101_AGCCTRL1 0x1C
#define CC1101_AGCCTRL0 0x1D
#define CC1101_FREND1   0x21
#define CC1101_FREND0   0x22
#define CC1101_FSCAL3   0x23
#define CC1101_FSCAL2   0x24
#define CC1101_FSCAL1   0x25
#define CC1101_FSCAL0   0x26
#define CC1101_FSTEST   0x29
#define CC1101_TEST2    0x2C
#define CC1101_TEST1    0x2D
#define CC1101_TEST0    0x2E
#define CC1101_PARTNUM  0x30
#define CC1101_PARTVERSION 0x31
#define CC1101_FREQEST  0x32
#define CC1101_MARCSTATE 0x35
#define CC1101_RXBYTES  0x3B
// Status registers (read with address | 0x80) — datasheet table 38:
//   0x3A TXBYTES · 0x3B RXBYTES · 0x3C RSSI · 0x3D MARCSTATE · 0x3E WORTIME1 · 0x3F WORTIME0
#define CC1101_ST_TXBYTES  0x3A
#define CC1101_ST_RXBYTES  0x3B
#define CC1101_ST_RSSI     0x3C
#define CC1101_ST_MARC     0x3D

#define CC1101_CMD_SRES  0x30
#define CC1101_CMD_SFSTXON 0x31
#define CC1101_CMD_SXOFF  0x32
#define CC1101_CMD_SCAL   0x33
#define CC1101_CMD_SRX    0x34
#define CC1101_CMD_STX    0x35
#define CC1101_CMD_SIDLE  0x36
#define CC1101_CMD_SAFC  0x37
#define CC1101_CMD_SWOR  0x38
#define CC1101_CMD_SPWD  0x39
#define CC1101_CMD_SFRX  0x3A
#define CC1101_CMD_SFTX  0x3B
#define CC1101_CMD_SWORRST 0x3C
#define CC1101_CMD_SNOP  0x3D

#define CC1101_FIFO_TX   0x3F
#define CC1101_FIFO_RX   0x3F

Cc1101Driver::Cc1101Driver(int csPin, int gdo0Pin, int gdo2Pin)
    : _cs(csPin), _gdo0(gdo0Pin), _gdo2(gdo2Pin) {
_spi = &sharedSpi();
}

void Cc1101Driver::waitReady() {
  uint32_t t0 = millis();
  while (digitalRead(_spi->pinSS()) == LOW && millis() - t0 < 100) { /* MISO low = busy */ }
}

uint8_t Cc1101Driver::readReg(uint8_t addr) {
  csLow();
  // Addresses 0x30-0x3D are status registers only with the burst bit set;
  // without it the same byte is a command strobe and the chip is never found.
  _spi->transfer(addr | (addr >= 0x30 ? 0xC0 : 0x80));
  uint8_t v = _spi->transfer(0x00);
  csHigh();
  return v;
}

void Cc1101Driver::writeReg(uint8_t addr, uint8_t val) {
  csLow();
  _spi->transfer(addr);
  _spi->transfer(val);
  csHigh();
}

uint8_t Cc1101Driver::strobe(uint8_t cmd) {
  csLow();
  uint8_t s = _spi->transfer(cmd);
  csHigh();
  return s;
}

bool Cc1101Driver::detect() {
  pinMode(_cs, OUTPUT);
  digitalWrite(_cs, HIGH);
  _spi->begin();
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  strobe(CC1101_CMD_SRES);
  delay(5);
  uint8_t part = readReg(CC1101_PARTNUM);
  uint8_t ver = readReg(CC1101_PARTVERSION);
  // Genuine CC1101: PARTNUM 0x00, PARTVERSION 0x14 (newer silicon 0x04).
  _present = (part == 0x00) && (ver == 0x14 || ver == 0x04);
  _spi->endTransaction();
  if (_present) {
    char buf[48];
    snprintf(buf, sizeof(buf), "PARTNUM=0x%02X PARTVERSION=0x%02X", part, ver);
    Serial.printf("[CC1101] detected: %s\n", buf);
  } else {
    Serial.printf("[CC1101] not found (PARTNUM=0x%02X PARTVERSION=0x%02X)\n", part, ver);
  }
  return _present;
}

void Cc1101Driver::applyDefaults() {
  // Sensible RX defaults: variable packet length, CRC on, GDO0 = pkt sync/RX done.
  writeReg(CC1101_IOCFG0, 0x0B);
  writeReg(CC1101_IOCFG2, 0x0B);
  writeReg(CC1101_PKTCTRL0, 0x05);       // variable length + CRC autoflush
  writeReg(CC1101_PKTCTRL1, 0x04);
  writeReg(CC1101_SYNC1, 0xD3);
  writeReg(CC1101_SYNC0, 0x91);
  writeReg(CC1101_MDMCFG2, 0x07);        // GFSK, 30/32 sync word bits, Manchester off
  writeReg(CC1101_MDMCFG1, 0x22);
  writeReg(CC1101_MDMCFG0, 0xF8);
  writeReg(CC1101_DEVIATN, 0x47);
  writeReg(CC1101_MCSM0, 0x18);          // auto RX/TX from IDLE
  writeReg(CC1101_AGCCTRL2, 0x03);
  writeReg(CC1101_AGCCTRL1, 0x00);
  writeReg(CC1101_AGCCTRL0, 0x91);
  writeReg(CC1101_FREND1, 0x56);
  writeReg(CC1101_FREND0, 0x10);
  writeReg(CC1101_FSCAL3, 0xA9);
  writeReg(CC1101_FSCAL2, 0x0A);
  writeReg(CC1101_FSCAL1, 0x20);
  writeReg(CC1101_FSCAL0, 0x0D);
  writeReg(CC1101_TEST2, 0x88);
  writeReg(CC1101_TEST1, 0x31);
  writeReg(CC1101_TEST0, 0x0B);
}

bool Cc1101Driver::setFreqRegs(uint32_t freqHz) {
  // FREQ = freq / (fxtal/2^16), fxtal = 26 MHz. FREQ is 24-bit: [23:16][15:8][7:0].
  if (freqHz < 300000000UL || freqHz > 928000000UL) return false;
  uint32_t f = (uint32_t)((double)freqHz / (26000000.0 / 65536.0) + 0.5);
  writeReg(CC1101_FREQ2, (f >> 16) & 0x3F);
  writeReg(CC1101_FREQ1, (f >> 8) & 0xFF);
  writeReg(CC1101_FREQ0, f & 0xFF);
  _freqHz = freqHz;
  return true;
}

bool Cc1101Driver::begin() {
  if (!_present) return false;
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  strobe(CC1101_CMD_SIDLE);
  strobe(CC1101_CMD_SCAL);
  delay(2);
  applyDefaults();
  setFreqRegs(_freqHz);
  pinMode(_gdo0, INPUT);
  pinMode(_gdo2, INPUT);
  _spi->endTransaction();
  _begun = true;
  return true;
}

void Cc1101Driver::end() {
  if (_present) strobe(CC1101_CMD_SPWD);
  _begun = false;
}

bool Cc1101Driver::tune(uint32_t freqHz) {
  if (!_present) return false;
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  strobe(CC1101_CMD_SIDLE);
  bool ok = setFreqRegs(freqHz);
  strobe(CC1101_CMD_SCAL);
  _spi->endTransaction();
  return ok;
}

int8_t Cc1101Driver::rssiDbm() {
  // RSSI status register 0x3C (datasheet table 38).
  uint8_t raw = readReg(CC1101_ST_RSSI);
  int16_t v = (int8_t)raw;
  // RSSI offset per datasheet: dBm = raw/2 - 74 (at 26 MHz crystal, mid gain).
  return (int8_t)(v / 2 - 74);
}

bool Cc1101Driver::scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
                        std::vector<SpectrumPoint>& out) {
  if (!_present || !_begun || steps == 0) return false;
  out.clear();
  out.reserve(steps);
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  strobe(CC1101_CMD_SIDLE);
  for (uint16_t i = 0; i < steps; i++) {
    uint32_t f = freqMinHz + (uint64_t)(freqMaxHz - freqMinHz) * i / (steps - 1);
    setFreqRegs(f);
    strobe(CC1101_CMD_SRX);
    delayMicroseconds(300);  // let AGC settle
    int8_t dbm = rssiDbm();
    uint8_t marc = readReg(CC1101_ST_MARC) & 0x1F;
    strobe(CC1101_CMD_SIDLE);
    SpectrumPoint p;
    p.freqHz = f;
    p.powerDbm = (float)dbm;
    p.snrDb = (marc == 0x0D) ? 10.0f : 0.0f;  // RX state ≈ carrier present
    out.push_back(p);
  }
  _spi->endTransaction();
  return true;
}

bool Cc1101Driver::receivePacket(std::vector<uint8_t>& out, uint32_t timeoutMs) {
  out.clear();
  if (!_present) return false;
  strobe(CC1101_CMD_SRX);
  uint32_t t0 = millis();
  while (digitalRead(_gdo0) == LOW && millis() - t0 < timeoutMs) { delay(1); }
  if (digitalRead(_gdo0) == LOW) { strobe(CC1101_CMD_SIDLE); return false; }
  uint8_t n = readReg(CC1101_ST_RXBYTES) & 0x7F;
  if (n == 0 || n > 61) { strobe(CC1101_CMD_SFRX); strobe(CC1101_CMD_SIDLE); return false; }
  csLow();
  _spi->transfer(0xFF);  // burst read FIFO
  for (uint8_t i = 0; i < n; i++) out.push_back(_spi->transfer(0x00));
  csHigh();
  strobe(CC1101_CMD_SFRX);
  strobe(CC1101_CMD_SIDLE);
  return true;
}

bool Cc1101Driver::classify(SignalClassification& out) {
  if (!_present || !_begun) return false;
  // Heuristic: sample RSSI + packet sync success at current tuning.
  strobe(CC1101_CMD_SRX);
  delay(2);  // RSSI is only meaningful while receiving
  int8_t dbm = rssiDbm();
  std::vector<uint8_t> pkt;
  bool got = receivePacket(pkt, 300);
  out.centerFreqMHz = _freqHz / 1e6f;
  out.snrDb = (float)dbm + 100.0f;
  if (got && !pkt.empty()) {
    out.protocol = "CC1101 packet (GFSK/FSK)";
    out.confidence = 0.8f;
    out.bandwidthKHz = 100.0f;
    out.notes = "valid sync word + CRC; payload " + String(pkt.size()) + " bytes";
  } else if (dbm > -95) {
    out.protocol = "Sub-GHz carrier (OOK/FSK?)";
    out.confidence = 0.45f;
    out.bandwidthKHz = 200.0f;
    out.notes = "RSSI above noise floor, no decodable packet";
  } else {
    out.protocol = "Noise floor";
    out.confidence = 0.9f;
    out.bandwidthKHz = 0.0f;
    out.notes = "no significant carrier at tuned frequency";
  }
  return true;
}

bool Cc1101Driver::transmit(const uint8_t* data, size_t len, uint32_t freqHz) {
  if (!_present || !_begun || len == 0 || len > 60) return false;
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  strobe(CC1101_CMD_SIDLE);
  setFreqRegs(freqHz);
  strobe(CC1101_CMD_SFTX);
  csLow();
  _spi->transfer(CC1101_FIFO_TX | 0x40);  // burst write
  _spi->transfer((uint8_t)len);
  for (size_t i = 0; i < len; i++) _spi->transfer(data[i]);
  csHigh();
  strobe(CC1101_CMD_STX);
  uint32_t t0 = millis();
  while (millis() - t0 < 500) {
    uint8_t marc = readReg(CC1101_ST_MARC) & 0x1F;
    if (marc == 0x01) break;  // IDLE = TX done
    delay(1);
  }
  strobe(CC1101_CMD_SIDLE);
  _spi->endTransaction();
  return true;
}

RadioInfo Cc1101Driver::info() {
  RadioInfo r;
  r.id = RadioId::Cc1101;
  r.name = "CC1101 sub-GHz";
  r.present = _present;
  r.healthy = healthy();
  r.detail = _present ? "300–928 MHz · OOK/GFSK/FSK/MSK" : "not detected on SPI bus";
  r.freqMinHz = 300000000;
  r.freqMaxHz = 928000000;
  r.canTransmit = true;
  r.calibratedDbm = true;
  return r;
}
