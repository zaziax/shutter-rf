#include <Arduino.h>
#include <SPI.h>
#include "driver/gpio.h"
#include "driver/pcnt.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

// Keep the existing S3 probe's fixed mapping. Never scan or swap pin directions.
constexpr gpio_num_t CLK = GPIO_NUM_4;
constexpr gpio_num_t SI = GPIO_NUM_5;
constexpr gpio_num_t SO = GPIO_NUM_6;
constexpr gpio_num_t CS = GPIO_NUM_7;
constexpr gpio_num_t GDO0_CLOCK = GPIO_NUM_8; // Module pin 3, input only.
constexpr gpio_num_t GDO2_READY = GPIO_NUM_9; // Module pin 8, input only.
constexpr uint32_t READY_US = 500000;
SPIClass spi(FSPI);
bool hardware = false;
unsigned halfPeriodUs = 10;

void level(gpio_num_t pin, int value) { gpio_set_level(pin, value); }
int pad(gpio_num_t pin) { return (REG_READ(GPIO_IN_REG) >> pin) & 1U; }
void deselect() { level(CS, 1); delayMicroseconds(10); }

void initPins() {
    for (gpio_num_t pin : {CS, CLK, SI}) {
        gpio_reset_pin(pin);
        level(pin, pin == CS ? 1 : 0);
        gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
    }
    gpio_reset_pin(SO);
    gpio_set_direction(SO, GPIO_MODE_INPUT);
    // A disconnected SO must time out, rather than produce false ready/zero ID.
    gpio_set_pull_mode(SO, GPIO_PULLUP_ONLY);
    delay(20);
}

bool checkOutputs() {
    bool ok = true;
    deselect();
    for (gpio_num_t pin : {CLK, SI, CS}) {
        int readings[2];
        for (int value = 0; value <= 1; ++value) {
            level(pin, value);
            delayMicroseconds(50);
            readings[value] = pad(pin);
            if (readings[value] != value) ok = false;
        }
        level(pin, pin == CS ? 1 : 0);
        Serial.printf("[PAD] GPIO%d drive0/read=%d drive1/read=%d\n", pin, readings[0], readings[1]);
    }
    Serial.printf("[PAD] ESP output-pad readback %s (does not measure the far end)\n", ok ? "PASS" : "FAIL");
    return ok;
}

void sampleSo(const char* state, gpio_pull_mode_t pull, const char* label) {
    gpio_set_pull_mode(SO, pull);
    delay(2);
    int high = 0, mismatches = 0;
    uint32_t start = millis();
    for (int i = 0; i < 100; ++i) {
        const int raw = pad(SO);
        high += raw;
        if (raw != digitalRead(SO)) ++mismatches;
        delay(1);
    }
    Serial.printf("[SO] CS=%s padCS=%d pull=%s HIGH=%d/100 raw-vs-Arduino-diff=%d window=%lums\n",
                  state, pad(CS), label, high, mismatches, (unsigned long)(millis() - start));
}

void biasProbe() {
    level(CLK, 0);
    level(SI, 0);
    deselect();
    sampleSo("HIGH", GPIO_PULLUP_ONLY, "UP");
    sampleSo("HIGH", GPIO_PULLDOWN_ONLY, "DOWN");
    level(CS, 0);
    delay(500);
    sampleSo("LOW", GPIO_PULLUP_ONLY, "UP");
    sampleSo("LOW", GPIO_PULLDOWN_ONLY, "DOWN");
    deselect();
    gpio_set_pull_mode(SO, GPIO_PULLUP_ONLY);
}

bool ready(const char* phase) {
    uint32_t start = micros();
    while (pad(SO)) {
        if ((uint32_t)(micros() - start) >= READY_US) {
            Serial.printf("[READY] %s TIMEOUT after %luus CS-pad=%d SO-raw=%d SO-Arduino=%d\n",
                          phase, (unsigned long)(micros() - start), pad(CS), pad(SO), digitalRead(SO));
            deselect();
            return false;
        }
        delayMicroseconds(10);
    }
    return true;
}

uint8_t transfer(uint8_t out) {
    if (hardware) return spi.transfer(out);
    uint8_t in = 0;
    for (int bit = 7; bit >= 0; --bit) {
        level(SI, (out >> bit) & 1U);
        delayMicroseconds(halfPeriodUs);
        level(CLK, 1);
        delayMicroseconds(halfPeriodUs);
        in = (in << 1) | pad(SO);
        level(CLK, 0);
    }
    return in;
}

bool resetChip() {
    // The TI manual-reset pulse is generated before attaching hardware SPI.
    hardware = false;
    deselect();
    level(CLK, 1);
    level(SI, 0);
    delayMicroseconds(10);
    level(CS, 0); delayMicroseconds(60);
    level(CS, 1); delayMicroseconds(60);
    level(CS, 0);
    if (!ready("before SRES")) { level(CLK, 0); return false; }
    level(CLK, 0);
    uint8_t status = transfer(0x30);
    delayMicroseconds(10);
    if (!ready("after SRES")) return false;
    deselect();
    Serial.printf("[RESET] completed, SRES status=0x%02X\n", status);
    return true;
}

bool readByte(uint8_t header, uint8_t& value) {
    level(CS, 0);
    if (!ready("read select")) return false;
    uint8_t status = transfer(header);
    value = transfer(0);
    deselect();
    Serial.printf("[SPI] header=0x%02X status=0x%02X data=0x%02X\n", header, status, value);
    return true;
}

bool writeByte(uint8_t addr, uint8_t value) {
    level(CS, 0);
    if (!ready("write select")) return false;
    transfer(addr);
    transfer(value);
    deselect();
    return true;
}

bool registerTest() {
    bool idsOk = true;
    uint8_t firstVersion = 0;
    for (int i = 0; i < 3; ++i) {
        uint8_t part = 0, version = 0;
        if (!readByte(0xF0, part) || !readByte(0xF1, version)) return false;
        if (part != 0 || version == 0 || version == 0xFF || (i && version != firstVersion)) idsOk = false;
        if (!i) firstVersion = version;
    }
    const uint8_t defaults[][2] = {{0x00,0x29},{0x01,0x2E},{0x02,0x3F},{0x04,0xD3},{0x05,0x91},{0x06,0xFF}};
    bool defaultsOk = true;
    for (const auto& reg : defaults) {
        uint8_t value = 0;
        if (!readByte(reg[0] | 0x80, value)) return false;
        if (value != reg[1]) defaultsOk = false;
        Serial.printf("[DEFAULT] reg=0x%02X expected=0x%02X actual=0x%02X\n", reg[0], reg[1], value);
    }
    uint8_t saved = 0, value = 0;
    if (!readByte(0x8A, saved)) return false;
    bool writesOk = true;
    for (uint8_t pattern : {0x55, 0xAA, 0x00, 0xFF}) {
        if (!writeByte(0x0A, pattern) || !readByte(0x8A, value)) { writesOk = false; break; }
        Serial.printf("[WRITEBACK] sent=0x%02X got=0x%02X\n", pattern, value);
        if (pattern != value) writesOk = false;
    }
    const bool restored = writeByte(0x0A, saved) && readByte(0x8A, value) && value == saved;
    Serial.printf("[RESULT] ID=%s RESET_DEFAULTS=%s WRITEBACK=%s RESTORE=%s\n",
                  idsOk ? "PASS" : "FAIL", defaultsOk ? "PASS" : "FAIL",
                  writesOk ? "PASS" : "FAIL", restored ? "PASS" : "FAIL");
    return idsOk && defaultsOk && writesOk && restored;
}

void runDiagnostic() {
    Serial.println("\n[S3DIAG] BEGIN fixed-v5");
    Serial.printf("[MCU] model=%s revision=%d SDK=%s\n", ESP.getChipModel(), ESP.getChipRevision(), ESP.getSdkVersion());
    Serial.printf("[PINS] CS=%d SCK=%d MOSI=%d MISO=%d\n", CS, CLK, SI, SO);
    initPins();
    if (!checkOutputs()) {
        Serial.println("[RESULT] GPIO output-pad mismatch; SPI tests stopped");
    } else {
        biasProbe();
        for (unsigned period : {10U, 50U}) {
            halfPeriodUs = period;
            Serial.printf("[TEST] software SPI mode0 half-period=%uus\n", period);
            if (resetChip()) registerTest();
            else Serial.println("[RESULT] no ready before SPI data; register values unavailable");
        }
        Serial.println("[TEST] hardware FSPI mode0 100000Hz, explicit GPIO mapping");
        halfPeriodUs = 10;
        if (resetChip()) {
            spi.begin(CLK, SO, SI, -1);
            spi.beginTransaction(SPISettings(100000, MSBFIRST, SPI_MODE0));
            gpio_set_pull_mode(SO, GPIO_PULLUP_ONLY);
            hardware = true;
            registerTest();
            deselect();
            spi.endTransaction();
            spi.end();
            hardware = false;
            initPins();
        } else {
            Serial.println("[RESULT] hardware transfer SKIPPED: peripheral not ready before clocks");
        }
    }
    deselect();
    Serial.println("[S3DIAG] END (send r to repeat; no RF TX)");
    Serial.flush();
}

void loopbackBytes(const char* label) {
    unsigned errors = 0;
    for (unsigned round = 0; round < 4; ++round) {
        for (unsigned value = 0; value < 256; ++value) {
            // Reverse every other sweep to exercise transitions at both ends.
            uint8_t sent = (round & 1) ? 255 - value : value;
            uint8_t received = transfer(sent);
            if (received != sent) {
                if (errors < 4) Serial.printf("[LOOP] mismatch TX=%02X RX=%02X\n", sent, received);
                ++errors;
            }
        }
    }
    Serial.printf("[LOOP] %s %s matched=%u/1024 errors=%u\n", label,
                  errors == 0 ? "PASS" : "FAIL", 1024 - errors, errors);
}

void runLoopback() {
    Serial.println("\n[LOOP] BEGIN v4 -- CC1101 must be disconnected; jumper GPIO5 to GPIO6");
    hardware = false;
    initPins();
    deselect(); // CS remains HIGH throughout; no peripheral commands are sent.
    level(SI, 0); delayMicroseconds(100);
    int low = pad(SO);
    level(SI, 1); delayMicroseconds(100);
    int high = pad(SO);
    level(SI, 0);
    Serial.printf("[LOOP] DC GPIO5->GPIO6 drive0/read=%d drive1/read=%d %s\n",
                  low, high, low == 0 && high == 1 ? "PASS" : "FAIL");
    halfPeriodUs = 10;
    loopbackBytes("software mode0 half-period=10us");
    halfPeriodUs = 50;
    loopbackBytes("software mode0 half-period=50us");
    spi.begin(CLK, SO, SI, -1);
    gpio_set_pull_mode(SO, GPIO_PULLUP_ONLY);
    hardware = true;
    spi.beginTransaction(SPISettings(100000, MSBFIRST, SPI_MODE0));
    loopbackBytes("hardware FSPI mode0 100kHz");
    spi.endTransaction();
    spi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    loopbackBytes("hardware FSPI mode0 1MHz");
    spi.endTransaction();
    spi.end();
    hardware = false;
    initPins();
    Serial.println("[LOOP] END -- this tests the ESP SPI data path, not the CC1101");
    Serial.flush();
}

bool counterOk(esp_err_t result, const char* operation) {
    if (result == ESP_OK) return true;
    Serial.printf("[CLOCK] counter error %s: %s\n", operation, esp_err_to_name(result));
    return false;
}

bool initCounterAndSelfTest() {
    pcnt_config_t cfg = {};
    // Internal GPIO routing tests the counter with SI while CS is HIGH.
    // The module sees no SCLK edges, so no SPI command is sent.
    cfg.pulse_gpio_num = SI;
    cfg.ctrl_gpio_num = PCNT_PIN_NOT_USED;
    cfg.lctrl_mode = PCNT_MODE_KEEP;
    cfg.hctrl_mode = PCNT_MODE_KEEP;
    cfg.pos_mode = PCNT_COUNT_INC;
    cfg.neg_mode = PCNT_COUNT_DIS;
    cfg.counter_h_lim = 30000;
    cfg.counter_l_lim = -30000;
    cfg.unit = PCNT_UNIT_0;
    cfg.channel = PCNT_CHANNEL_0;
    if (!counterOk(pcnt_unit_config(&cfg), "config")) return false;
    pcnt_counter_pause(PCNT_UNIT_0);
    pcnt_filter_disable(PCNT_UNIT_0);
    gpio_set_direction(SI, GPIO_MODE_INPUT_OUTPUT);
    level(SI, 0);
    pcnt_counter_clear(PCNT_UNIT_0);
    pcnt_counter_resume(PCNT_UNIT_0);
    for (int i = 0; i < 1000; ++i) {
        level(SI, 1); delayMicroseconds(5);
        level(SI, 0); delayMicroseconds(5);
    }
    pcnt_counter_pause(PCNT_UNIT_0);
    int16_t count = 0;
    if (!counterOk(pcnt_get_counter_value(PCNT_UNIT_0, &count), "self-test read")) return false;
    Serial.printf("[CLOCK] counter self-test expected=1000 actual=%d %s\n", count, count == 1000 ? "PASS" : "FAIL");
    if (count != 1000) return false;
    return counterOk(pcnt_set_pin(PCNT_UNIT_0, PCNT_CHANNEL_0, GDO0_CLOCK, PCNT_PIN_NOT_USED), "GDO0 route");
}

int biasedHighCount(gpio_num_t pin, gpio_pull_mode_t pull) {
    gpio_set_pull_mode(pin, pull);
    delay(2);
    int high = 0;
    for (int i = 0; i < 32; ++i) {
        high += gpio_get_level(pin);
        delayMicroseconds(100);
    }
    return high;
}

void runClockProbe() {
    Serial.println("\n[CLOCK] BEGIN v5 -- cold power-on required; no SPI commands sent");
    Serial.println("[CLOCK] module pin3 GDO0 -> GPIO8; module pin8 GDO2 -> GPIO9");
    Serial.println("[CLOCK] reset defaults: GDO0=XOSC/192 (~135417Hz for 26MHz), GDO2=CHIP_RDYn");
    initPins();
    level(CLK, 0);
    level(SI, 0);
    deselect();
    pinMode(GDO0_CLOCK, INPUT);
    pinMode(GDO2_READY, INPUT);
    if (!initCounterAndSelfTest()) {
        Serial.println("[CLOCK] END -- counter failed; no conclusion about CC1101");
        return;
    }
    gpio_set_pull_mode(GDO0_CLOCK, GPIO_PULLDOWN_ONLY);
    for (int csLevel : {1, 0, 1}) {
        level(CS, csLevel);
        delay(500);
        Serial.printf("[CLOCK] CS=%d padCS=%d\n", csLevel, pad(CS));
        for (int i = 0; i < 3; ++i) {
            pcnt_counter_clear(PCNT_UNIT_0);
            uint32_t start = micros();
            pcnt_counter_resume(PCNT_UNIT_0);
            delayMicroseconds(10000);
            pcnt_counter_pause(PCNT_UNIT_0);
            uint32_t elapsed = micros() - start;
            int16_t count = 0;
            if (!counterOk(pcnt_get_counter_value(PCNT_UNIT_0, &count), "GDO0 read")) {
                deselect();
                Serial.println("[CLOCK] END -- read failed");
                return;
            }
            Serial.printf("[CLOCK] GDO0 sample=%d pulses=%d window_us=%lu approx_Hz=%.0f\n",
                          i + 1, count, (unsigned long)elapsed, count * 1000000.0 / elapsed);
        }
        for (gpio_num_t pin : {GDO2_READY, SO}) {
            int up = biasedHighCount(pin, GPIO_PULLUP_ONLY);
            int down = biasedHighCount(pin, GPIO_PULLDOWN_ONLY);
            Serial.printf("[CLOCK] %s pullUP_HIGH=%d/32 pullDOWN_HIGH=%d/32\n",
                          pin == SO ? "SO" : "GDO2", up, down);
            gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
        }
    }
    pcnt_counter_pause(PCNT_UNIT_0);
    deselect();
    Serial.println("[CLOCK] END -- compare clock and ready signals; zero pulses alone is not a damage verdict");
    Serial.flush();
}

void setup() {
    Serial.begin(115200);
    delay(2000);
    initPins();
    Serial.println("\n[S3DIAG] fixed-v5 ready; CS=7 SCK=4 MOSI=5 MISO=6");
    Serial.println("Commands: r=SPI diagnostic; l=loopback; c=cold-power GDO0/GDO2 probe (GPIO8/GPIO9)");
}

void loop() {
    if (Serial.available()) {
        int command = Serial.read();
        if (command == 'r') runDiagnostic();
        else if (command == 'l') runLoopback();
        else if (command == 'c') runClockProbe();
        else if (command == 't') {
            initPins();
            bool ok = initCounterAndSelfTest();
            if (ok) pcnt_counter_pause(PCNT_UNIT_0);
            Serial.printf("[COUNTER] END self-test=%s; module not measured\n", ok ? "PASS" : "FAIL");
        }
    }
    delay(10);
}
