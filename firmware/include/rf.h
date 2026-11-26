#pragma once
#include <stdint.h>
#include <stddef.h>

enum RfTxMode : uint8_t {
    RF_TX_AUTO = 0,   // 有 RMT 用 RMT，否则软件时序
    RF_TX_RMT  = 1,
    RF_TX_SOFT = 2,
};

namespace rf {

void begin();

// ---- 接收 ----
void   armCapture();                                  // 进接收态 + 清缓冲 + 开始等边沿
void   rearmCapture();                                // 只清缓冲重来，不动射频状态
void   disarmCapture();
bool   captureReady();                                // 缓冲满 或 静默 CAP_SILENCE_MS
size_t capturePulses(uint16_t* out, size_t cap);      // 取走数据并停止

// ---- 发射 ----
bool transmitPulses(const uint16_t* pulses, size_t n,
                    uint8_t repeats, uint16_t gapUs);
bool transmitEv1527(uint32_t code, uint8_t bits, uint16_t tUs, uint8_t repeats);

// ---- 后端 ----
RfTxMode    txMode();        // 解析 AUTO 后的实际后端
const char* txModeName();
void        setTxMode(RfTxMode m);

} // namespace rf
