#include "rf.h"
#include "config.h"
#include "cc1101.h"
#include "ev1527.h"
#include <Arduino.h>

#if defined(ESP32)
  #include "driver/rmt.h"
#endif

namespace {

// ---------------------------------------------------------------------------
//  边沿捕获
// ---------------------------------------------------------------------------
volatile uint16_t s_dur[CAP_MAX_PULSES];
volatile uint16_t s_head     = 0;
volatile uint32_t s_lastEdge = 0;
volatile bool     s_armed    = false;
volatile bool     s_started  = false;
volatile bool     s_full     = false;

// 注意：先判断 s_armed 再调 micros()。
// 写 NVS 时 Flash 被占用，若此时进中断并调用位于 Flash 的 micros() 会崩。
void IRAM_ATTR isrEdge() {
    if (!s_armed) return;
    uint32_t now = micros();
    uint32_t d   = now - s_lastEdge;
    s_lastEdge   = now;

    if (!s_started) { s_started = true; return; }   // 起始沿本身不是一个脉冲
    if (s_head >= CAP_MAX_PULSES) { s_full = true; return; }
    s_dur[s_head++] = (d > 0xFFFFu) ? 0xFFFFu : (uint16_t)d;
}

bool     s_pinAttached = false;
RfTxMode s_mode        = RF_TX_AUTO;
bool     s_rmtReady    = false;

void attachEdge() {
    if (s_pinAttached) return;
    attachInterrupt(digitalPinToInterrupt(PIN_CC_GDO0), isrEdge, CHANGE);
    s_pinAttached = true;
}

void detachEdge() {
    if (!s_pinAttached) return;
    detachInterrupt(digitalPinToInterrupt(PIN_CC_GDO0));
    s_pinAttached = false;
}

// ---------------------------------------------------------------------------
//  发射：RMT 硬件时序（ESP32 系列）
// ---------------------------------------------------------------------------
bool rmtBegin() {
#if defined(ESP32)
    // 不用 RMT_DEFAULT_CONFIG_TX 宏：不同 IDF 版本对 rmt_config_t 的字段
    // 定义不一致（flags 有的是位域结构体），逐个赋值最稳。
    rmt_config_t cfg = {};
    cfg.rmt_mode      = RMT_MODE_TX;
    cfg.channel       = RMT_CHANNEL_0;
    cfg.gpio_num      = (gpio_num_t)PIN_CC_GDO0;
    cfg.clk_div       = 80;          // 80MHz / 80 = 1MHz，即 1 tick = 1µs
    cfg.mem_block_num = 1;

    cfg.tx_config.loop_en              = false;
    cfg.tx_config.carrier_en           = false;   // 载波由 OOK 调制器产生，不用 RMT 自己的载波
    cfg.tx_config.idle_output_en       = true;
    cfg.tx_config.idle_level           = RMT_IDLE_LEVEL_LOW;
    cfg.tx_config.carrier_level        = RMT_CARRIER_LEVEL_HIGH;
    cfg.tx_config.carrier_freq_hz      = 38000;
    cfg.tx_config.carrier_duty_percent = 50;

    if (rmt_config(&cfg) != ESP_OK) {
        LOG("[rf] rmt_config 失败\n");
        return false;
    }
    if (rmt_driver_install(RMT_CHANNEL_0, 0, 0) != ESP_OK) {
        LOG("[rf] rmt_driver_install 失败\n");
        return false;
    }
    return true;
#else
    return false;
#endif
}

bool rmtSend(const uint16_t* p, size_t n) {
#if defined(ESP32)
    rmt_item32_t items[(CAP_MAX_PULSES / 2) + 2];
    size_t cnt = 0;
    const size_t maxItems = sizeof(items) / sizeof(items[0]);

    for (size_t i = 0; i < n && cnt < maxItems; i += 2) {
        uint16_t d0 = p[i] ? p[i] : 1;
        uint16_t d1 = (i + 1 < n) ? (p[i + 1] ? p[i + 1] : 1) : 1;
        items[cnt].level0    = 1;
        items[cnt].duration0 = d0;
        items[cnt].level1    = 0;
        items[cnt].duration1 = d1;
        cnt++;
    }
    if (cnt == 0) return false;
    return rmt_write_items(RMT_CHANNEL_0, items, cnt, true) == ESP_OK;
#else
    (void)p; (void)n;
    return false;
#endif
}

// ---------------------------------------------------------------------------
//  发射：软件时序（兜底，任何平台都能跑）
// ---------------------------------------------------------------------------
void softSend(const uint16_t* p, size_t n) {
    bool lvl = true;
    for (size_t i = 0; i < n; i++) {
        digitalWrite(PIN_CC_GDO0, lvl ? HIGH : LOW);
        delayMicroseconds(p[i]);
        lvl = !lvl;
    }
    digitalWrite(PIN_CC_GDO0, LOW);
}

} // namespace

// ---------------------------------------------------------------------------

void rf::begin() {
    pinMode(PIN_CC_GDO0, INPUT);
    s_lastEdge = micros();
    attachEdge();

#if defined(ESP32)
    s_rmtReady = rmtBegin();
    if (!s_rmtReady) {
        LOG("[rf] RMT 不可用，发射退回软件时序\n");
    }
#endif
    LOG("[rf] 发射后端 = %s\n", txModeName());
}

void rf::armCapture() {
    radio.enterRx();               // 先在硬件上进入接收态
    rearmCapture();
}

void rf::rearmCapture() {
    noInterrupts();
    s_head     = 0;
    s_full     = false;
    s_started  = false;
    s_lastEdge = micros();
    s_armed    = true;
    interrupts();
}

void rf::disarmCapture() {
    noInterrupts();
    s_armed = false;
    interrupts();
}

bool rf::captureReady() {
    if (!s_armed) return false;
    if (s_full)   return true;
    if (s_head == 0) return false;
    return (micros() - s_lastEdge) > (uint32_t)CAP_SILENCE_MS * 1000u;
}

size_t rf::capturePulses(uint16_t* out, size_t cap) {
    noInterrupts();
    s_armed = false;
    size_t n = s_head;
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; i++) out[i] = s_dur[i];
    interrupts();
    return n;
}

bool rf::transmitPulses(const uint16_t* pulses, size_t n,
                        uint8_t repeats, uint16_t gapUs) {
    if (pulses == nullptr || n == 0) return false;
    if (repeats == 0) repeats = 1;
    if (repeats > RF_MAX_REPEATS) repeats = RF_MAX_REPEATS;

    detachEdge();
    noInterrupts();
    s_armed = false;
    interrupts();

    // 先进 IDLE，再把 GDO0 交给 ESP 驱动，避免两边同时驱动引脚
    radio.idle();
    pinMode(PIN_CC_GDO0, OUTPUT);
    digitalWrite(PIN_CC_GDO0, LOW);

    radio.enterTx();               // 内部会等 PLL 锁定

    const bool useRmt = (s_rmtReady && s_mode != RF_TX_SOFT);
    bool ok = true;

    for (uint8_t r = 0; r < repeats; r++) {
        digitalWrite(PIN_CC_GDO0, LOW);
        delayMicroseconds(40);

        bool sent;
        if (useRmt) {
            sent = rmtSend(pulses, n);
        } else {
            softSend(pulses, n);
            sent = true;
        }
        if (!sent) { ok = false; break; }

        digitalWrite(PIN_CC_GDO0, LOW);
        if (r + 1 < repeats) delayMicroseconds(gapUs);
    }

    // 收尾：引脚回到输入，射频回到接收态
    pinMode(PIN_CC_GDO0, INPUT);
    radio.enterRx();

    noInterrupts();
    s_lastEdge = micros();
    interrupts();
    attachEdge();

    return ok;
}

bool rf::transmitEv1527(uint32_t code, uint8_t bits, uint16_t tUs, uint8_t repeats) {
    uint16_t buf[2 + 2 * 32];
    size_t n = ev1527Encode(code, bits, tUs, buf, sizeof(buf) / sizeof(buf[0]));
    if (n == 0) return false;
    return transmitPulses(buf, n, repeats, RF_FRAME_GAP_US);
}

RfTxMode rf::txMode() {
    if (s_mode == RF_TX_AUTO) return s_rmtReady ? RF_TX_RMT : RF_TX_SOFT;
    return s_mode;
}

const char* rf::txModeName() {
    return txMode() == RF_TX_RMT ? "rmt" : "soft";
}

void rf::setTxMode(RfTxMode m) {
    s_mode = m;
}
