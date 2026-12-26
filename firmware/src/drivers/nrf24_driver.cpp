#include "nrf24_driver.h"

#define NRF_CONFIG      0x00
#define NRF_EN_AA       0x01
#define NRF_EN_RXADDR   0x02
#define NRF_SETUP_AW    0x03
#define NRF_SETUP_RETR  0x04
#define NRF_RF_CH       0x05
#define NRF_RF_SETUP    0x06
#define NRF_STATUS      0x07
#define NRF_RX_ADDR_P0  0x0A
#define NRF_TX_ADDR     0x10
#define NRF_FIFO_STATUS 0x17
#define NRF_RPD         0x09

#define NRF_CMD_FLUSH_TX 0xE1
#define NRF_CMD_FLUSH_RX 0xE2
#define NRF_CMD_NOP      0xFF
#define NRF_CMD_W_TX_PAYLOAD 0xA0
#define NRF_CMD_R_RX_PAYLOAD 0x61

Nrf24Driver::Nrf24Driver(int csPin, int cePin) : _cs(csPin), _ce(cePin) {
_spi = &sharedSpi();
}

uint8_t Nrf24Driver::cmd(uint8_t c) {
  digitalWrite(_cs, LOW);
  uint8_t s = _spi->transfer(c);
  digitalWrite(_cs, HIGH);
  return s;
}
uint8_t Nrf24Driver::rd(uint8_t reg) {
  digitalWrite(_cs, LOW);
  _spi->transfer(reg & 0x1F);
  uint8_t v = _spi->transfer(0xFF);
  digitalWrite(_cs, HIGH);
  return v;
}
void Nrf24Driver::wr(uint8_t reg, uint8_t val) {
  digitalWrite(_cs, LOW);
  _spi->transfer((reg & 0x1F) | 0x20);
  _spi->transfer(val);
  digitalWrite(_cs, HIGH);
}
void Nrf24Driver::wrBuf(uint8_t reg, const uint8_t* buf, size_t len) {
  digitalWrite(_cs, LOW);
  _spi->transfer((reg & 0x1F) | 0x20);
  for (size_t i = 0; i < len; i++) _spi->transfer(buf[i]);
  digitalWrite(_cs, HIGH);
}
void Nrf24Driver::rdBuf(uint8_t reg, uint8_t* buf, size_t len) {
  digitalWrite(_cs, LOW);
  _spi->transfer(reg & 0x1F);
  for (size_t i = 0; i < len; i++) buf[i] = _spi->transfer(0xFF);
  digitalWrite(_cs, HIGH);
}

bool Nrf24Driver::detect() {
  pinMode(_cs, OUTPUT);
  pinMode(_ce, OUTPUT);
  digitalWrite(_cs, HIGH);
  digitalWrite(_ce, LOW);
  _spi->begin();
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  // Signature test: write a known TX_ADDR and read it back.
  static const uint8_t probe[5] = {'S', 'F', 'R', 'F', 'X'};
  wrBuf(NRF_TX_ADDR, probe, 5);
  uint8_t back[5] = {0};
  rdBuf(NRF_TX_ADDR, back, 5);
  uint8_t fifo = rd(NRF_FIFO_STATUS);
  _spi->endTransaction();
  bool echo = memcmp(probe, back, 5) == 0;
  _present = echo && (fifo & 0x30) != 0x30;  // not both FIFOs fully stuck
  Serial.printf("[nRF24] detect: echo=%d FIFO_STATUS=0x%02X -> %s\n", echo, fifo,
                _present ? "present" : "absent");
  return _present;
}

bool Nrf24Driver::begin() {
  if (!_present) return false;
  _spi->beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  wr(NRF_CONFIG, 0x0E);       // CRC 2-byte, PWR_UP, PTX standby
  delay(5);                   // power-down -> standby settle
  wr(NRF_EN_AA, 0x01);
  wr(NRF_EN_RXADDR, 0x01);
  wr(NRF_SETUP_AW, 0x03);     // 5-byte addresses
  wr(NRF_SETUP_RETR, 0x3F);
  wr(NRF_RF_SETUP, 0x07);     // 1 Mbps, 0 dBm
  wr(NRF_RF_CH, _channel);
  wr(NRF_STATUS, 0x70);       // clear IRQ flags
  cmd(NRF_CMD_FLUSH_TX);
  cmd(NRF_CMD_FLUSH_RX);
  _spi->endTransaction();
  _begun = true;
  return true;
}

void Nrf24Driver::end() {
  if (_present) wr(NRF_CONFIG, 0x08);  // power down
  _begun = false;
}

bool Nrf24Driver::tune(uint32_t freqHz) {
  if (!_present) return false;
  _channel = freqToChannel(freqHz);
  _freqHz = 2400000000UL + (uint32_t)_channel * 1000000UL;
  wr(NRF_RF_CH, _channel);
  return true;
}

bool Nrf24Driver::scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
                       std::vector<SpectrumPoint>& out) {
  if (!_present || !_begun) return false;
  out.clear();
  out.reserve(steps);
  // RX mode on, CE high → RPD indicates carrier > -64 dBm on current channel.
  wr(NRF_CONFIG, 0x0F);  // PWR_UP + PRIM_RX
  delay(2);
  for (uint16_t i = 0; i < steps; i++) {
    uint32_t f = freqMinHz + (uint64_t)(freqMaxHz - freqMinHz) * i / (steps > 1 ? (steps - 1) : 1);
    uint8_t ch = freqToChannel(f);
    wr(NRF_RF_CH, ch);
    digitalWrite(_ce, HIGH);
    delayMicroseconds(200);  // RX settle + RPD integration
    digitalWrite(_ce, LOW);  // latches RPD for this channel
    uint8_t rpd = rd(NRF_RPD) & 0x01;
    SpectrumPoint p;
    p.freqHz = 2400000000UL + (uint32_t)ch * 1000000UL;
    // nRF24 has no RSSI register: RPD is binary. Map to indicative levels and
    // flag calibratedDbm=false in info() so the UI labels it "carrier detect".
    p.powerDbm = rpd ? -58.0f : -95.0f;
    p.snrDb = rpd ? 12.0f : 0.0f;
    out.push_back(p);
  }
  digitalWrite(_ce, LOW);
  return true;
}

bool Nrf24Driver::receivePacket(std::vector<uint8_t>& out, uint32_t timeoutMs) {
  out.clear();
  if (!_present || !_begun) return false;
  wr(NRF_CONFIG, 0x0F);  // RX mode, PWR_UP
  digitalWrite(_ce, HIGH);
  uint32_t t0 = millis();
  bool got = false;
  while (millis() - t0 < timeoutMs) {
    uint8_t st = rd(NRF_STATUS);
    if (st & 0x40) {  // RX_DR
      uint8_t buf[32];
      digitalWrite(_cs, LOW);
      _spi->transfer(NRF_CMD_R_RX_PAYLOAD);
      for (int i = 0; i < 32; i++) buf[i] = _spi->transfer(0xFF);
      digitalWrite(_cs, HIGH);
      wr(NRF_STATUS, 0x40);
      out.assign(buf, buf + 32);
      got = true;
      break;
    }
    delay(1);
  }
  digitalWrite(_ce, LOW);
  return got;
}

bool Nrf24Driver::classify(SignalClassification& out) {
  if (!_present || !_begun) return false;
  out.centerFreqMHz = _freqHz / 1e6f;
  out.bandwidthKHz = 2000.0f;
  std::vector<uint8_t> pkt;
  if (receivePacket(pkt, 400)) {
    out.protocol = "nRF24/ESB-like packet";
    out.confidence = 0.75f;
    out.snrDb = 15.0f;
    out.notes = "decoded 32-byte payload on channel " + String(_channel);
  } else {
    uint8_t rpd = rd(NRF_RPD) & 0x01;
    if (rpd) {
      out.protocol = "2.4 GHz carrier (non-nRF24?)";
      out.confidence = 0.4f;
      out.snrDb = 8.0f;
      out.notes = "carrier detected, no ESB packet — likely Wi-Fi/BLE/Zigbee energy";
    } else {
      out.protocol = "Noise floor";
      out.confidence = 0.9f;
      out.snrDb = 0.0f;
      out.notes = "no carrier on channel " + String(_channel);
    }
  }
  return true;
}

bool Nrf24Driver::transmit(const uint8_t* data, size_t len, uint32_t freqHz) {
  if (!_present || !_begun || len == 0 || len > 32) return false;
  tune(freqHz);
  wr(NRF_CONFIG, 0x0E);  // TX mode
  digitalWrite(_cs, LOW);
  _spi->transfer(NRF_CMD_W_TX_PAYLOAD);
  for (size_t i = 0; i < len; i++) _spi->transfer(data[i]);
  digitalWrite(_cs, HIGH);
  digitalWrite(_ce, HIGH);
  delayMicroseconds(20);
  digitalWrite(_ce, LOW);
  uint32_t t0 = millis();
  while (millis() - t0 < 200) {
    uint8_t st = rd(NRF_STATUS);
    if (st & 0x20) { wr(NRF_STATUS, 0x20); break; }  // TX_DS
    if (st & 0x10) { wr(NRF_STATUS, 0x10); cmd(NRF_CMD_FLUSH_TX); break; }  // MAX_RT
    delay(1);
  }
  return true;
}

RadioInfo Nrf24Driver::info() {
  RadioInfo r;
  r.id = RadioId::Nrf24;
  r.name = "nRF24L01+ 2.4 GHz";
  r.present = _present;
  r.healthy = healthy();
  r.detail = _present ? "126 ch · 250k/1M/2M · carrier-detect survey" : "not detected on SPI bus";
  r.freqMinHz = 2400000000UL;
  r.freqMaxHz = 2525000000UL;
  r.canTransmit = true;
  r.calibratedDbm = false;  // RPD is binary — UI must say so
  return r;
}
