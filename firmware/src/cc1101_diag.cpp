#ifdef CC1101_DIAGNOSTIC
#include <Arduino.h>
#include "cc1101.h"

void setup() {
    Serial.begin(115200);
    delay(2000);
    Serial.println("\nCC1101 fixed-pin SPI diagnostic v2 (no WiFi, no RF transmit)");
    const bool passed = radio.begin();
    Serial.println(passed ? "[diag] PASS: SPI communication verified; reset to repeat"
                          : "[diag] FAIL: save the complete log above; reset to repeat");
}

void loop() {
    delay(1000);
}
#endif
