/**
 * ESP32-S3 上的 CC1101 全引脚扫描
 *
 * 不管模块接在哪个 GPIO 上，都会把候选集合的所有排列试一遍：
 *   信号脚 {2,3,4,5,6,7,10,11,12,13}，CS 试 {7,10}
 * 每 5 秒重扫一次。
 */

#include <Arduino.h>

static const int PINS[] = {2, 3, 4, 5, 6, 7, 10, 11, 12, 13};
static const int NPINS = 10;
static const int CS_LIST[] = {7, 10};
static const int NCS = 2;

static int s_sck = 4, s_mosi = 5, s_miso = 6, s_cs = 7;

static uint8_t swXfer(uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(s_mosi, ((out >> i) & 1) ? HIGH : LOW);
    delayMicroseconds(3);
    digitalWrite(s_sck, HIGH);
    delayMicroseconds(3);
    in = (uint8_t)((in << 1) | (digitalRead(s_miso) ? 1 : 0));
    delayMicroseconds(1);
    digitalWrite(s_sck, LOW);
    delayMicroseconds(3);
  }
  return in;
}

static void setupPins() {
  pinMode(s_cs, OUTPUT);
  digitalWrite(s_cs, HIGH);
  pinMode(s_sck, OUTPUT);
  digitalWrite(s_sck, LOW);
  pinMode(s_mosi, OUTPUT);
  digitalWrite(s_mosi, LOW);
  pinMode(s_miso, INPUT);
  delay(2);
}

static uint8_t readReg(uint8_t addr) {
  digitalWrite(s_cs, LOW);
  delayMicroseconds(3);
  swXfer((uint8_t)(addr | 0xC0));
  uint8_t v = swXfer(0x00);
  digitalWrite(s_cs, HIGH);
  delayMicroseconds(3);
  return v;
}

static void resetChip() {
  digitalWrite(s_cs, HIGH); delayMicroseconds(5);
  digitalWrite(s_cs, LOW);  delayMicroseconds(60);
  digitalWrite(s_cs, HIGH); delayMicroseconds(60);
  digitalWrite(s_cs, LOW);  delayMicroseconds(3);
  swXfer(0x30);
  digitalWrite(s_cs, HIGH); delayMicroseconds(300);
}

static void releaseAll() {
  for (int i = 0; i < NPINS; i++) pinMode(PINS[i], INPUT);
}

static int scanOnce() {
  int hits = 0;
  for (int ci = 0; ci < NCS; ci++) {
    s_cs = CS_LIST[ci];
    for (int a = 0; a < NPINS; a++) {
      if (PINS[a] == s_cs) continue;
      for (int b = 0; b < NPINS; b++) {
        if (b == a || PINS[b] == s_cs) continue;
        for (int c = 0; c < NPINS; c++) {
          if (c == a || c == b || PINS[c] == s_cs) continue;

          s_sck = PINS[a];
          s_mosi = PINS[b];
          s_miso = PINS[c];

          setupPins();
          resetChip();
          uint8_t ver = readReg(0x31);
          if (ver != 0x00 && ver != 0xFF) {
            Serial.printf(">>> 命中！CS=%d SCK=%d MOSI=%d MISO=%d  VERSION=0x%02X\n",
                          s_cs, s_sck, s_mosi, s_miso, ver);
            hits++;
          }
          releaseAll();
        }
      }
    }
  }
  Serial.printf("--- 本轮命中 %d 个 ---\n", hits);
  return hits;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println();
  Serial.println("### S3 CC1101 FULL SCAN ###");
}

void loop() {
  scanOnce();
  Serial.println("(5 秒后重扫)");
  delay(5000);
}
