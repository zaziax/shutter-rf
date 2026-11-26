/**
 * 芯片存在性判定
 *
 * CC1101 的 SO(MISO) 在 CS 高时是高阻，CS 低时由芯片驱动。
 * 所以：给 MISO 开内部上拉和下拉各读一次
 *   两次不同 -> 高阻（没人驱动）
 *   两次相同 -> 被驱动（芯片活着，且在选中状态）
 *
 * 如果 CS 拉低后 MISO 仍然"高阻"，说明芯片根本没接手总线。
 */

#include <Arduino.h>

static const int PIN_CS = 7;
static const int MISO_CANDIDATES[] = {10, 5, 2, 3, 4, 6};
static const int NMISO = 6;

static bool isFloating(int pin) {
  pinMode(pin, INPUT_PULLUP);
  delay(3);
  int a = digitalRead(pin);
  pinMode(pin, INPUT_PULLDOWN);
  delay(3);
  int b = digitalRead(pin);
  pinMode(pin, INPUT);
  return a != b;
}

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println();
  Serial.println("### CHIP PRESENCE ###");

  pinMode(PIN_CS, OUTPUT);

  for (int i = 0; i < NMISO; i++) {
    int m = MISO_CANDIDATES[i];

    digitalWrite(PIN_CS, HIGH);   // 未选中
    delay(3);
    bool floIdle = isFloating(m);
    int idleVal = digitalRead(m);

    digitalWrite(PIN_CS, LOW);    // 选中
    delay(3);
    bool floSel = isFloating(m);
    int selVal = digitalRead(m);

    digitalWrite(PIN_CS, HIGH);
    delay(3);

    Serial.printf("GPIO%-2d CS高: 悬空=%d(电平%d) | CS低: 悬空=%d(电平%d)  %s\n",
                  m, floIdle, idleVal, floSel, selVal,
                  (!floSel) ? "<= 被驱动了！芯片活着" : "");
  }

  Serial.println();
  Serial.println("如果所有行 CS低 仍然显示 悬空=1，说明没有任何一根脚被芯片驱动");
  Serial.println("### DONE ###");
}

void loop() {
  delay(5000);
  Serial.println("(idle)");
}
