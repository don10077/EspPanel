#include "Sht41.h"

#include <Arduino.h>
#include <Wire.h>

namespace panel {
namespace sht41 {

namespace {

constexpr int SdaPin = 1;                 ///< H1: GPIO1
constexpr int SclPin = 2;                 ///< H1: GPIO2
constexpr uint32_t BusHz = 100000;        ///< 100 кГц с запасом на провода до ниши
constexpr uint8_t Addr = 0x44;            ///< адрес SHT41 по умолчанию
constexpr uint8_t CmdMeasureHigh = 0xFD;  ///< высокая точность, до 8.3 мс
constexpr uint8_t CmdSoftReset = 0x94;    ///< программный сброс, до 1 мс

/// CRC-8 Sensirion: полином 0x31, начальное значение 0xFF.
uint8_t crc8(const uint8_t* d, size_t n) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
  }
  return crc;
}

bool g_started = false;

}  // namespace

bool begin() {
  g_started = Wire1.begin(SdaPin, SclPin, BusHz);
  // Встроенный нагреватель датчика никогда не включаем: он греет кристалл
  // на десятки градусов и портит показания для регулятора.
  return g_started;
}

void end() {
  if (g_started) Wire1.end();
  g_started = false;
}

bool read(float& tempC, float& rh) {
  if (!g_started) return false;
  Wire1.beginTransmission(Addr);
  Wire1.write(CmdMeasureHigh);
  if (Wire1.endTransmission() != 0) return false;  // NACK — датчика нет на шине
  delay(10);                                        // время измерения по даташиту

  uint8_t buf[6];
  if (Wire1.requestFrom(Addr, (uint8_t)sizeof(buf)) != sizeof(buf)) return false;
  for (uint8_t& b : buf) b = Wire1.read();
  // Ответ: T_msb T_lsb CRC | RH_msb RH_lsb CRC
  if (crc8(buf, 2) != buf[2] || crc8(buf + 3, 2) != buf[5]) return false;

  const uint16_t rawT = (uint16_t(buf[0]) << 8) | buf[1];
  const uint16_t rawRH = (uint16_t(buf[3]) << 8) | buf[4];
  tempC = -45.0f + 175.0f * rawT / 65535.0f;  // формулы из даташита SHT4x
  rh = -6.0f + 125.0f * rawRH / 65535.0f;
  if (rh < 0.0f) rh = 0.0f;
  if (rh > 100.0f) rh = 100.0f;
  return true;
}

void recover() {
  end();
  delay(2);
  begin();
  Wire1.beginTransmission(Addr);
  Wire1.write(CmdSoftReset);
  Wire1.endTransmission();
  delay(2);
}

}  // namespace sht41
}  // namespace panel
