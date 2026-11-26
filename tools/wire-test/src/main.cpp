/**
 * 接线通断测试固件（配合万用表）
 *
 * 依次让 CSN / SCK / MOSI / MISO 以 2Hz 翻转，串口打印"现在测哪根"。
 * 万用表黑笔接 GND，红笔点模块对应针，应看到 0V <-> 3.3V 跳变。
 * 不跳变 = 这根线没到模块（或到了错的脚）。
 *
 * 测 MISO 时由 ESP32 主动驱动该线（此时 CS 保持高，芯片的 SO 是高阻，不会冲突）。
 */

#include <Arduino.h>

static const int PIN_SCK = 4;
static const int PIN_MISO = 5;
static const int PIN_MOSI = 6;
static const int PIN_CS = 7;

struct Line {
  const char *name;
  int pin;
  int modulePin;
};

static const Line LINES[] = {
  {"CSN", PIN_CS,   4},
  {"SCK", PIN_SCK,  5},
  {"MOSI", PIN_MOSI, 6},
  {"MISO", PIN_MISO, 7},
};
static const int LINE_COUNT = 4;

void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);      // 让芯片始终不被选中，SO 保持高阻
  Serial.println();
  Serial.println("### WIRE TEST ###");
  Serial.println("万用表直流电压档，黑笔接 GND，红笔点【模块】对应针");
  Serial.println("每根测 10 秒，应看到 0V <-> 3.3V 跳变");
  Serial.println();
}

void loop() {
  static int lastLine = -1;
  static int lastLevel = -1;

  uint32_t t = millis();
  int line = (t / 10000) % LINE_COUNT;
  int level = (t / 500) % 2;      // 每 500ms 翻转

  if (line != lastLine) {
    // 切换前把 MISO 恢复成输入，避免长期驱动
    if (lastLine >= 0) pinMode(LINES[lastLine].pin, INPUT);
    lastLine = line;
    lastLevel = -1;
    pinMode(LINES[line].pin, OUTPUT);
    Serial.println();
    Serial.printf(">>> 测 %s：ESP32 GPIO%d  ->  模块 %d 号脚\n",
                  LINES[line].name, LINES[line].pin, LINES[line].modulePin);
  }

  if (level != lastLevel) {
    lastLevel = level;
    digitalWrite(LINES[line].pin, level ? HIGH : LOW);
    Serial.printf("    %s %s\n", LINES[line].name, level ? "HIGH 3.3V" : "LOW  0V");
  }

  delay(20);
}
