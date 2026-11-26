#pragma once
#include <stdint.h>

enum { SLOT_OPEN = 0, SLOT_STOP = 1, SLOT_CLOSE = 2, SLOT_COUNT = 3 };

// 设备只存"射频参数"，显示名由云端负责
struct SlotCfg {
    uint32_t code;      // 24 bit EV1527 码
    uint16_t tUs;       // 单位时隙
    uint8_t  bits;      // 固定 24
    uint8_t  learned;   // 0/1
};

namespace store {

void begin();

SlotCfg&    slot(int idx);
const char* slotId(int idx);        // "open" / "stop" / "close"
int         slotFromId(const char* id);   // 非法返回 -1

void saveSlot(int idx);
void clearSlot(int idx);

float   freq();
uint8_t repeats();
uint8_t txModeRaw();               // 0=AUTO 1=RMT 2=SOFT

void setFreq(float mhz);
void setRepeats(uint8_t r);
void setTxModeRaw(uint8_t m);

void factoryReset();

} // namespace store
