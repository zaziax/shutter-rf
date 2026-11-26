/**
 * 引脚接线地图（客观测量，不依赖任何文字描述）
 *
 * 对每个候选 GPIO：先开内部上拉读一次，再开内部下拉读一次。
 *   上拉=1 下拉=0  -> 高阻（悬空，或者接在芯片的输入/高阻输出上）
 *   两次都是 0     -> 被拉死在低电平（接 GND，或被芯片驱动低）
 *   两次都是 1     -> 被拉死在高电平（接 3.3V，或被芯片驱动高）
 *
 * 由此可以看出：哪根线其实是地、哪根其实是电源、哪根接在芯片的高阻脚上。
 */

#include <Arduino.h>

static const int PINS[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 18, 19, 20, 21};
static const int NPINS = 15;

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println();
  Serial.println("### PIN MAP ###");

  for (int i = 0; i < NPINS; i++) {
    int p = PINS[i];

    pinMode(p, INPUT_PULLUP);
    delay(3);
    int up = digitalRead(p);

    pinMode(p, INPUT_PULLDOWN);
    delay(3);
    int dn = digitalRead(p);

    pinMode(p, INPUT);
    delay(1);

    const char* verdict;
    if (up != dn)            verdict = "高阻/悬空";
    else if (dn == 0)        verdict = "** 固定在低（接地或驱动低）";
    else                     verdict = "** 固定在高（接3.3V或驱动高）";

    Serial.printf("GPIO%-2d  上拉=%d 下拉=%d  ->  %s\n", p, up, dn, verdict);
  }

  Serial.println();
  Serial.println("解读：");
  Serial.println("  某脚 固定在低  -> 很可能是你接的 GND");
  Serial.println("  某脚 固定在高  -> 很可能是你接的 VCC");
  Serial.println("  某脚 高阻      -> 接在芯片输入(SCK/MOSI/CS)或 SO 上");
  Serial.println("### MAP DONE ###");
}

void loop() {
  delay(5000);
  Serial.println("(idle)");
}
