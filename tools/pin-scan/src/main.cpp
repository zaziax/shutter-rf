/**
 * 穷举扫描：所有可能被接线的 GPIO 全排列
 *
 * 信号脚候选：0,1,2,3,4,5,6,8,9,10,11,12,13（板子引出的全部普通 GPIO）
 * CS 候选：7, 10
 *
 * 每一轮都重新扫一遍，方便你边接线边看结果。
 */

#include <Arduino.h>

static const int PINS[] = {0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13};
static const int NPINS = 13;
static const int CS_LIST[] = {7, 10};
static const int NCS = 2;

static uint8_t swXfer(int sck, int mosi, int miso, uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(mosi, ((out >> i) & 1) ? HIGH : LOW);
    delayMicroseconds(3);
    digitalWrite(sck, HIGH);
    delayMicroseconds(3);
    in = (uint8_t)((in << 1) | (digitalRead(miso) ? 1 : 0));
    delayMicroseconds(1);
    digitalWrite(sck, LOW);
    delayMicroseconds(3);
  }
  return in;
}

static uint8_t readVersion(int cs, int sck, int mosi, int miso) {
  pinMode(cs, OUTPUT);
  digitalWrite(cs, HIGH);
  pinMode(sck, OUTPUT);
  digitalWrite(sck, LOW);
  pinMode(mosi, OUTPUT);
  digitalWrite(mosi, LOW);
  pinMode(miso, INPUT);

  digitalWrite(cs, HIGH); delayMicroseconds(5);
  digitalWrite(cs, LOW);  delayMicroseconds(60);
  digitalWrite(cs, HIGH); delayMicroseconds(60);

  digitalWrite(cs, LOW); delayMicroseconds(5);
  swXfer(sck, mosi, miso, 0x30);
  digitalWrite(cs, HIGH); delayMicroseconds(300);

  digitalWrite(cs, LOW); delayMicroseconds(5);
  swXfer(sck, mosi, miso, 0xF1);
  uint8_t v = swXfer(sck, mosi, miso, 0x00);
  digitalWrite(cs, HIGH);

  pinMode(sck, INPUT);
  pinMode(mosi, INPUT);
  pinMode(cs, INPUT);
  pinMode(miso, INPUT);
  return v;
}

static void releaseAll() {
  for (int i = 0; i < NPINS; i++) pinMode(PINS[i], INPUT);
  for (int i = 0; i < NCS; i++) pinMode(CS_LIST[i], INPUT);
}

static void scanOnce() {
  int hits = 0;
  for (int ci = 0; ci < NCS; ci++) {
    int cs = CS_LIST[ci];
    for (int a = 0; a < NPINS; a++) {
      if (PINS[a] == cs) continue;
      for (int b = 0; b < NPINS; b++) {
        if (b == a || PINS[b] == cs) continue;
        for (int c = 0; c < NPINS; c++) {
          if (c == a || c == b || PINS[c] == cs) continue;
          uint8_t v = readVersion(cs, PINS[a], PINS[b], PINS[c]);
          if (v != 0x00 && v != 0xFF) {
            Serial.printf(">>> 命中！CS=%d SCK=%d MOSI=%d MISO=%d  VERSION=0x%02X\n",
                          cs, PINS[a], PINS[b], PINS[c], v);
            hits++;
          }
          releaseAll();
        }
      }
    }
  }
  Serial.printf("--- 本轮扫完，命中 %d 个 ---\n", hits);
}

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println();
  Serial.println("### EXHAUSTIVE PIN SCAN ###");
  Serial.print("候选: ");
  for (int i = 0; i < NPINS; i++) Serial.printf("%d ", PINS[i]);
  Serial.printf("| CS: 7,10\n");
}

void loop() {
  scanOnce();
  Serial.println("(5 秒后重扫，可以边接线边等)");
  delay(5000);
}
