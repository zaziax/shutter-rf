/**
 * SPI 环回自测（只测 ESP32 侧，不需要模块参与）
 *
 * 用法：把开发板上的 GPIO6(MOSI) 和 GPIO5(MISO) 用一根杜邦线直接短接，
 *       模块端的这两根线先拔掉，然后上电看串口。
 *
 * 结果：
 *   LOOPBACK OK   -> ESP32 的 SPI 外设 + 这两个引脚 + 我的代码都正常，
 *                    那 VERSION=0x00 就只能是模块侧的问题
 *   LOOPBACK FAIL -> 是我这边的问题（代码或引脚），我改
 */

#include <Arduino.h>
#include <SPI.h>

static const int PIN_SCK = 4;
static const int PIN_MISO = 5;
static const int PIN_MOSI = 6;
static const int PIN_CS = 7;

// 软件 SPI：手动翻转，不经过 SPI 外设
static uint8_t swTransfer(uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_MOSI, ((out >> i) & 1) ? HIGH : LOW);
    delayMicroseconds(3);
    digitalWrite(PIN_SCK, HIGH);
    delayMicroseconds(3);
    in = (uint8_t)((in << 1) | (digitalRead(PIN_MISO) ? 1 : 0));
    delayMicroseconds(3);
    digitalWrite(PIN_SCK, LOW);
    delayMicroseconds(3);
  }
  return in;
}

static void runTest() {
  Serial.begin(115200);
  delay(1000);
  Serial.println();
  Serial.println("### SPI LOOPBACK TEST ###");
  Serial.println("前提：GPIO6(MOSI) 和 GPIO5(MISO) 已用杜邦线直接短接");

  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_SCK, OUTPUT);
  digitalWrite(PIN_SCK, LOW);
  pinMode(PIN_MISO, INPUT);

  // ---- 硬件 SPI ----
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  delay(50);
  Serial.printf("SPI.bus() = %p (null 表示外设没启起来)\n", (void*)SPI.bus());

  // 如果 begin() 真的把 GPIO6 接给了 SPI 外设，下面 digitalWrite 就不该影响引脚
  pinMode(PIN_MOSI, OUTPUT);
  digitalWrite(PIN_MOSI, HIGH); delayMicroseconds(20);
  int hi = digitalRead(PIN_MISO);
  digitalWrite(PIN_MOSI, LOW); delayMicroseconds(20);
  int lo = digitalRead(PIN_MISO);
  Serial.printf("GPIO 直驱 MOSI: HIGH->MISO=%d  LOW->MISO=%d\n", hi, lo);
  Serial.println(hi == 1 && lo == 0 ? "  -> 引脚仍在 GPIO 手里（SPI 没接手）"
                                    : "  -> 引脚已被 SPI 外设接管");

  int hwPass = 0, hwTotal = 0;
  const uint8_t patterns[] = {0x55, 0xAA, 0x00, 0xFF, 0x0F, 0xF0};
  for (uint8_t p : patterns) {
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    uint8_t got = SPI.transfer(p);
    SPI.endTransaction();
    hwTotal++;
    if (got == p) hwPass++;
    Serial.printf("  hw  发 0x%02X -> 收 0x%02X  %s\n", p, got, got == p ? "OK" : "**NG**");
    delay(50);
  }

  // ---- 软件 SPI ----
  int swPass = 0, swTotal = 0;
  pinMode(PIN_SCK, OUTPUT);
  pinMode(PIN_MOSI, OUTPUT);
  for (uint8_t p : patterns) {
    uint8_t got = swTransfer(p);
    swTotal++;
    if (got == p) swPass++;
    Serial.printf("  sw  发 0x%02X -> 收 0x%02X  %s\n", p, got, got == p ? "OK" : "**NG**");
    delay(50);
  }

  Serial.println();
  Serial.printf("硬件 SPI : %d/%d %s\n", hwPass, hwTotal, hwPass == hwTotal ? "LOOPBACK OK" : "LOOPBACK FAIL");
  Serial.printf("软件 SPI : %d/%d %s\n", swPass, swTotal, swPass == swTotal ? "LOOPBACK OK" : "LOOPBACK FAIL");
  Serial.println();
  if (hwPass == hwTotal && swPass == swTotal) {
    Serial.println("=> ESP32 侧完全正常，问题在模块或接线");
  } else if (hwPass != hwTotal && swPass == swTotal) {
    Serial.println("=> 软件 SPI 正常但硬件 SPI 不通：SPI 外设/引脚映射有问题");
  } else {
    Serial.println("=> 两种都不通：GPIO5/GPIO6 之间没短接上，或者引脚坏了");
  }
  Serial.println("### DONE ###");
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_SCK, OUTPUT);
  digitalWrite(PIN_SCK, LOW);
  pinMode(PIN_MISO, INPUT);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  delay(50);
}

void loop() {
  // 每 4 秒重测一次，这样你可以边接短接线边看结果
  runTest();
  Serial.println("---- 4 秒后重测 ----");
  delay(4000);
}
