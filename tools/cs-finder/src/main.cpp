/**
 * CS / MISO 定位器
 *
 * 对每个候选脚 p：把它当 CS 拉低，然后检查其它脚哪个从"悬空"变成"被驱动"。
 * CC1101 在 CS 拉低后会驱动 SO(MISO)，所以 (p, 被驱动的那个脚) 就是 (CS, MISO)。
 */

#include <Arduino.h>

static const int PINS[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
static const int NPINS = 14;

static bool isFloating(int pin) {
  pinMode(pin, INPUT_PULLUP);
  delay(2);
  int a = digitalRead(pin);
  pinMode(pin, INPUT_PULLDOWN);
  delay(2);
  int b = digitalRead(pin);
  pinMode(pin, INPUT);
  return a != b;
}

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println();
  Serial.println("### CS/MISO FINDER ###");

  for (int i = 0; i < NPINS; i++) {
    int cs = PINS[i];

    pinMode(cs, OUTPUT);
    digitalWrite(cs, HIGH);
    delay(2);

    // 先记录 CS 高时哪些脚是"被驱动"的（可能是 GDO0 这类常驻输出）
    bool idleDriven[NPINS];
    for (int k = 0; k < NPINS; k++) {
      idleDriven[k] = (PINS[k] != cs) ? !isFloating(PINS[k]) : false;
    }

    digitalWrite(cs, LOW);
    delay(2);

    for (int k = 0; k < NPINS; k++) {
      if (PINS[k] == cs) continue;
      bool nowDriven = !isFloating(PINS[k]);
      if (nowDriven && !idleDriven[k]) {
        Serial.printf(">>> CS=GPIO%d 拉低后，GPIO%d 被驱动  => CS=%d, MISO=%d\n",
                      cs, PINS[k], cs, PINS[k]);
      }
    }

    digitalWrite(cs, HIGH);
    pinMode(cs, INPUT);
    delay(1);
  }

  Serial.println("### DONE ###");
}

void loop() {
  delay(5000);
}
