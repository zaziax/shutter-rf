/**
 * 硬件 SPI vs 软件 SPI 对照探测
 *
 * 目的：区分两种失败
 *   A. 硬件 SPI 外设没工作（代码/外设问题）—— 软件 SPI 能读出 0x14
 *   B. 芯片真的没响应（模块/接线问题）—— 两种方式都读 0
 *
 * 不需要改接线：软件 SPI 直接手动翻转 GPIO4/6、读 GPIO5。
 */

#include <Arduino.h>
#include <SPI.h>

static const int PIN_SCK = 4;
static const int PIN_MISO = 5;
static const int PIN_MOSI = 6;
static const int PIN_CS = 7;

// ---------------- 软件 SPI（约 100kHz，CC1101 完全够）----------------
static uint8_t swTransfer(uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_MOSI, ((out >> i) & 1) ? HIGH : LOW);
    delayMicroseconds(2);
    digitalWrite(PIN_SCK, HIGH);
    delayMicroseconds(2);
    in = (uint8_t)((in << 1) | (digitalRead(PIN_MISO) ? 1 : 0));
    delayMicroseconds(2);
    digitalWrite(PIN_SCK, LOW);
    delayMicroseconds(2);
  }
  return in;
}

static void swReadStatus(uint8_t addr, uint8_t &b1, uint8_t &b2) {
  digitalWrite(PIN_CS, LOW);
  delayMicroseconds(5);
  b1 = swTransfer(addr | 0xC0);
  b2 = swTransfer(0x00);
  digitalWrite(PIN_CS, HIGH);
  delayMicroseconds(5);
}

static void hwReadStatus(uint8_t addr, uint8_t &b1, uint8_t &b2) {
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_CS, LOW);
  delayMicroseconds(5);
  b1 = SPI.transfer(addr | 0xC0);
  b2 = SPI.transfer(0x00);
  digitalWrite(PIN_CS, HIGH);
  SPI.endTransaction();
  delayMicroseconds(5);
}

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println();
  Serial.println("### HW-SPI vs SW-SPI ###");

  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_SCK, OUTPUT);
  digitalWrite(PIN_SCK, LOW);
  pinMode(PIN_MOSI, OUTPUT);
  digitalWrite(PIN_MOSI, LOW);
  pinMode(PIN_MISO, INPUT);

  // 先把硬件 SPI 初始化好（后面做对照）
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  delay(50);

  // 手动复位
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(5);
  digitalWrite(PIN_CS, LOW);  delayMicroseconds(50);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);

  Serial.println("--- 硬件 SPI 读 VERSION(0x31) ---");
  for (int i = 0; i < 3; i++) {
    uint8_t b1, b2;
    hwReadStatus(0x31, b1, b2);
    Serial.printf("  hw #%d  b1=0x%02X b2=0x%02X\n", i, b1, b2);
    delay(200);
  }

  Serial.println("--- 软件 SPI 读 VERSION(0x31) ---");
  for (int i = 0; i < 5; i++) {
    uint8_t b1, b2;
    swReadStatus(0x31, b1, b2);
    Serial.printf("  sw #%d  b1=0x%02X b2=0x%02X\n", i, b1, b2);
    delay(200);
  }

  Serial.println("--- 软件 SPI 读 PARTNUM(0x30) ---");
  for (int i = 0; i < 3; i++) {
    uint8_t b1, b2;
    swReadStatus(0x30, b1, b2);
    Serial.printf("  sw #%d  b1=0x%02X b2=0x%02X\n", i, b1, b2);
    delay(200);
  }

  Serial.println("### DONE ###");
}

void loop() {
  delay(5000);
  Serial.println("(alive)");
}
