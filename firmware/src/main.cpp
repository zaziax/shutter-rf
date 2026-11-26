#include <Arduino.h>
#include <stdlib.h>
#include <string.h>
#include <freertos/queue.h>

#include "config.h"
#include "site_config.h"
#include "cc1101.h"
#include "ev1527.h"
#include "rf.h"
#include "store.h"
#include "hub.h"

// ===========================================================================
//  命令队列：MQTT 任务只入队，主循环执行（射频发射会阻塞几百毫秒）
// ===========================================================================
static QueueHandle_t s_cmdQ = nullptr;

static unsigned long nowS() { return millis() / 1000UL; }

// ===========================================================================
//  学习状态
// ===========================================================================
static const uint32_t LEARN_DEFAULT_MS = 60000;

static bool     s_learning     = false;
static int      s_learnSlot    = -1;
static uint32_t s_learnStart   = 0;
static uint32_t s_learnTimeout = LEARN_DEFAULT_MS;

static uint16_t s_buf[CAP_MAX_PULSES];

// ===========================================================================
//  上报节流
// ===========================================================================
static bool     s_stateDue     = true;
static bool     s_bootPending  = true;
static uint32_t s_lastStatePub = 0;

// ===========================================================================
//  发布辅助
// ===========================================================================
static void sendAck(const char* cmd, bool ok, const char* detail) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "{\"cmd\":\"%s\",\"ok\":%s,\"detail\":\"%s\",\"ts\":%lu}",
        cmd, ok ? "true" : "false", detail, nowS());
    hub::publishAck(buf);
    LOG("[cmd] %s -> %s (%s)\n", cmd, ok ? "ok" : "fail", detail);
}

static void publishTxEvent(int slot, int repeats, bool ok) {
    char buf[200];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"tx\",\"ts\":%lu,\"slot\":\"%s\",\"repeats\":%d,\"ok\":%s,\"mode\":\"%s\"}",
        nowS(), store::slotId(slot), repeats,
        ok ? "true" : "false", rf::txModeName());
    hub::publishEvent(buf);
}

static void publishLearned(int slot, const Ev1527Frame& f, int rssi) {
    char buf[220];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"learned\",\"ts\":%lu,\"slot\":\"%s\",\"code\":\"%06X\","
        "\"bits\":%u,\"t\":%u,\"rssi\":%d,\"frames\":%u}",
        nowS(), store::slotId(slot),
        (unsigned)f.code, (unsigned)f.bits, (unsigned)f.tUs, rssi, (unsigned)f.frames);
    hub::publishEvent(buf);
    LOG("[learn] 成功 slot=%s code=%06X t=%u frames=%u\n",
        store::slotId(slot), (unsigned)f.code, (unsigned)f.tUs, (unsigned)f.frames);
}

static void publishLearnFailed(int slot, const char* reason,
                               const uint16_t* raw, size_t rawN) {
    char buf[420];
    int c = snprintf(buf, sizeof(buf),
        "{\"type\":\"learn_failed\",\"ts\":%lu,\"slot\":\"%s\",\"reason\":\"%s\",\"raw\":[",
        nowS(), store::slotId(slot), reason);

    if (raw != nullptr && rawN > 0) {
        size_t m = rawN > 40 ? 40 : rawN;
        for (size_t i = 0; i < m && c > 0 && c < (int)sizeof(buf) - 12; i++) {
            c += snprintf(buf + c, sizeof(buf) - c, i ? ",%u" : "%u", (unsigned)raw[i]);
        }
    }
    if (c > 0 && c < (int)sizeof(buf) - 3) snprintf(buf + c, sizeof(buf) - c, "]}");

    hub::publishEvent(buf);
    LOG("[learn] 失败 slot=%s reason=%s\n", store::slotId(slot), reason);
}

// ===========================================================================
//  命令解析：<cmd>[,<arg1>[,<arg2>]]
// ===========================================================================
static int splitCsv(char* s, char** out, int maxOut) {
    if (s == nullptr || maxOut <= 0) return 0;
    int n = 0;
    out[n++] = s;
    for (char* p = s; *p != '\0'; ++p) {
        if (*p == ',') {
            *p = '\0';
            if (n < maxOut) out[n++] = p + 1;
        }
    }
    return n;
}

static void doPress(char** f, int nf) {
    if (nf < 2 || f[1] == nullptr) { sendAck("press", false, "bad_cmd"); return; }

    int slot = store::slotFromId(f[1]);
    if (slot < 0) { sendAck("press", false, "bad_cmd"); return; }

    int repeats = (nf >= 3 && f[2] != nullptr) ? atoi(f[2]) : store::repeats();
    if (repeats < 1 || repeats > RF_MAX_REPEATS) repeats = store::repeats();

    const SlotCfg& s = store::slot(slot);
    if (!s.learned) { sendAck("press", false, "not_learned"); return; }
    if (!radio.ok()) { sendAck("press", false, "radio_fail"); return; }

    bool ok = rf::transmitEv1527(s.code, s.bits, s.tUs, (uint8_t)repeats);

    char detail[40];
    snprintf(detail, sizeof(detail), "%dx %s", repeats, rf::txModeName());
    sendAck("press", ok, ok ? detail : "tx_fail");
    publishTxEvent(slot, repeats, ok);
    s_stateDue = true;
}

static void doLearn(char** f, int nf) {
    if (nf < 2 || f[1] == nullptr) { sendAck("learn", false, "bad_cmd"); return; }

    int slot = store::slotFromId(f[1]);
    if (slot < 0) { sendAck("learn", false, "bad_cmd"); return; }
    if (!radio.ok()) { sendAck("learn", false, "radio_fail"); return; }

    long timeout = LEARN_DEFAULT_MS;
    if (nf >= 3 && f[2] != nullptr) timeout = atol(f[2]);
    if (timeout < 5000 || timeout > 120000) timeout = LEARN_DEFAULT_MS;

    rf::armCapture();
    s_learning     = true;
    s_learnSlot    = slot;
    s_learnStart   = millis();
    s_learnTimeout = (uint32_t)timeout;

    sendAck("learn", true, "learning");
    LOG("[learn] 等待信号 slot=%s timeout=%ldms\n", store::slotId(slot), timeout);
}

static void doConfig(char** f, int nf) {
    // 第二段（repeats）可省略：省略时沿用设备当前值。
    // 服务端在只改频率时会发 `config,433.92`，旧固件要求必须两段，会回 bad_cmd。
    if (nf < 2 || f[1] == nullptr || f[1][0] == '\0') {
        sendAck("config", false, "bad_cmd");
        return;
    }

    float freq = strtof(f[1], nullptr);
    int   rep  = (nf >= 3 && f[2] != nullptr && f[2][0] != '\0')
                     ? atoi(f[2])
                     : (int)store::repeats();

    if (freq < RF_MIN_FREQ_MHZ || freq > RF_MAX_FREQ_MHZ) {
        sendAck("config", false, "bad_cmd");
        return;
    }
    if (rep < 1 || rep > RF_MAX_REPEATS) rep = store::repeats();

    store::setFreq(freq);
    store::setRepeats((uint8_t)rep);
    radio.setFrequency(freq);
    rf::armCapture();

    char detail[48];
    snprintf(detail, sizeof(detail), "%.2fMHz %dx", (double)freq, rep);
    sendAck("config", true, detail);
    s_stateDue = true;
}

static void processCommand(char* line) {
    char* f[4] = {nullptr};
    int nf = splitCsv(line, f, 4);
    if (nf < 1) return;

    const char* cmd = f[0];

    if (strcmp(cmd, "press") == 0) {
        doPress(f, nf);
    } else if (strcmp(cmd, "learn") == 0) {
        doLearn(f, nf);
    } else if (strcmp(cmd, "cancel") == 0) {
        if (s_learning) {
            rf::disarmCapture();
            s_learning = false;
            publishLearnFailed(s_learnSlot, "cancel", nullptr, 0);
        }
        sendAck("cancel", true, "cancelled");
    } else if (strcmp(cmd, "config") == 0) {
        doConfig(f, nf);
    } else if (strcmp(cmd, "reboot") == 0) {
        sendAck("reboot", true, "rebooting");
        delay(500);
        ESP.restart();
    } else {
        // 不回显外部输入，避免把奇怪字符塞进 JSON
        sendAck("unknown", false, "bad_cmd");
    }
}

static void onMqttCommand(const char* data, int len) {
    if (s_cmdQ == nullptr || data == nullptr || len <= 0 || len >= CMD_MAX_LEN) return;
    char buf[CMD_MAX_LEN];
    memcpy(buf, data, len);
    buf[len] = '\0';
    if (xQueueSend(s_cmdQ, buf, 0) != pdTRUE) {
        LOG("[cmd] 队列满，丢弃\n");
    }
}

// ===========================================================================
//  学习轮询
// ===========================================================================
// 判断这一段像不像"真的遥控器信号"：
// EV1527 的同步头是 31T 的低电平，底噪不可能持续这么久。
// 不这样判的话，OOK 接收端的底噪会几毫秒填满缓冲区，学习会被误判成解码失败。
//
// 阈值要按最"快"的遥控器算：T 可低至 250µs，31T 只有 7750µs。
// 原来写 8000 会把这类快码当成底噪丢掉，学习表现为一直超时。
static bool looksLikeSignal(const uint16_t* d, size_t n) {
    uint16_t mx = 0;
    for (size_t i = 0; i < n; i++) {
        if (d[i] > mx) mx = d[i];
    }
    return mx >= 6000;
}

static void learnLoop() {
    if (!s_learning) return;

    if (millis() - s_learnStart > s_learnTimeout) {
        rf::disarmCapture();
        s_learning = false;
        publishLearnFailed(s_learnSlot, "timeout", nullptr, 0);
        return;
    }

    if (!rf::captureReady()) return;

    size_t n = rf::capturePulses(s_buf, CAP_MAX_PULSES);
    int rssi = radio.rssiDbm();

    Ev1527Frame f;
    bool ok = ev1527Decode(s_buf, n, f) && f.frames >= LEARN_MIN_FRAMES;

    if (ok) {
        SlotCfg& s = store::slot(s_learnSlot);
        s.code    = f.code;
        s.bits    = f.bits;
        s.tUs     = f.tUs;
        s.learned = 1;
        store::saveSlot(s_learnSlot);

        s_learning = false;
        publishLearned(s_learnSlot, f, rssi);
        s_stateDue = true;
        return;
    }

    if (n >= LEARN_NOISE_PULSES && looksLikeSignal(s_buf, n)) {
        // 确实收到了东西，但不是 EV1527，把原始波形带上去方便排查
        s_learning = false;
        publishLearnFailed(s_learnSlot, "decode", s_buf, n);
        return;
    }

    rf::rearmCapture();   // 只是底噪，清空重来
}

// ===========================================================================
//  setup / loop
// ===========================================================================
void setup() {
    Serial.begin(115200);
    delay(300);

    LOG("\n\n=====================================\n");
    LOG("  xmodual 卷帘门控制 v%s\n", FW_VERSION);
    LOG("  deviceId = %s\n", DEVICE_ID);
    LOG("  网页地址 = %s\n", WEB_URL);
    LOG("  MQTT     = %s:%d\n", MQTT_HOST, MQTT_PORT);
    LOG("=====================================\n");

    store::begin();

    bool radioOk = radio.begin();
    radio.setFrequency(store::freq());
    if (radioOk && radio.ok()) {
        rf::begin();
        rf::setTxMode((RfTxMode)store::txModeRaw());
        rf::armCapture();
    } else {
        LOG("[main] CC1101 未就绪，射频功能不可用\n");
    }

    s_cmdQ = xQueueCreate(4, CMD_MAX_LEN);
    if (s_cmdQ == nullptr) LOG("[main] 命令队列创建失败\n");

    hub::setCommandHandler(onMqttCommand);
    hub::begin();
}

void loop() {
    hub::loop();
    learnLoop();

    if (s_cmdQ != nullptr) {
        char cmd[CMD_MAX_LEN];
        if (xQueueReceive(s_cmdQ, cmd, 0) == pdTRUE) {
            processCommand(cmd);
        }
    }

    if (s_bootPending && hub::mqttConnected()) {
        s_bootPending = false;
        char buf[160];
        snprintf(buf, sizeof(buf),
            "{\"type\":\"boot\",\"ts\":%lu,\"fw\":\"%s\",\"radio\":\"%s\",\"ver\":%u}",
            nowS(), FW_VERSION, radio.ok() ? "ok" : "fail", (unsigned)radio.version());
        hub::publishEvent(buf);
    }

    if (hub::mqttConnected() &&
        (s_stateDue || (millis() - s_lastStatePub) > STATE_INTERVAL_MS)) {
        s_stateDue = false;
        s_lastStatePub = millis();
        hub::publishState();
    }

    delay(5);
}
