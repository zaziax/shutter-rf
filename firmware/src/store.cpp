#include "store.h"
#include "config.h"
#include "rf.h"
#include <Preferences.h>
#include <string.h>

namespace {

const char* SLOT_IDS[SLOT_COUNT] = {"open", "stop", "close"};

constexpr uint32_t CFG_MAGIC = 0x53485554;   // "SHUT"

struct PersistCfg {
    uint32_t magic;
    float    freq;
    uint8_t  repeats;
    uint8_t  txMode;
    uint8_t  _pad[2];
};

Preferences prefs;
SlotCfg     s_slots[SLOT_COUNT];
PersistCfg  s_cfg;

void slotKey(int idx, char* out, size_t cap) {
    snprintf(out, cap, "s%d", idx);
}

void saveCfg() {
    prefs.putBytes("cfg", &s_cfg, sizeof(s_cfg));
}

} // namespace

void store::begin() {
    prefs.begin("shutter", false);

    size_t got = prefs.getBytes("cfg", &s_cfg, sizeof(s_cfg));
    if (got != sizeof(s_cfg) || s_cfg.magic != CFG_MAGIC ||
        s_cfg.freq < RF_MIN_FREQ_MHZ || s_cfg.freq > RF_MAX_FREQ_MHZ) {
        LOG("[store] 配置损坏或首次启动，写入默认值\n");
        s_cfg.magic   = CFG_MAGIC;
        s_cfg.freq    = RF_DEFAULT_FREQ_MHZ;
        s_cfg.repeats = RF_DEFAULT_REPEATS;
        s_cfg.txMode  = RF_TX_AUTO;
        saveCfg();
    }

    for (int i = 0; i < SLOT_COUNT; i++) {
        char key[8];
        slotKey(i, key, sizeof(key));
        SlotCfg t;
        size_t n = prefs.getBytes(key, &t, sizeof(t));
        if (n == sizeof(t) && t.bits >= 16 && t.bits <= 32 && t.learned == 1) {
            s_slots[i] = t;
        } else {
            memset(&s_slots[i], 0, sizeof(SlotCfg));
        }
    }
}

SlotCfg& store::slot(int idx) {
    if (idx < 0) idx = 0;
    if (idx >= SLOT_COUNT) idx = SLOT_COUNT - 1;
    return s_slots[idx];
}

const char* store::slotId(int idx) {
    if (idx < 0) idx = 0;
    if (idx >= SLOT_COUNT) idx = SLOT_COUNT - 1;
    return SLOT_IDS[idx];
}

int store::slotFromId(const char* id) {
    if (id == nullptr) return -1;
    for (int i = 0; i < SLOT_COUNT; i++) {
        if (strcmp(id, SLOT_IDS[i]) == 0) return i;
    }
    return -1;
}

void store::saveSlot(int idx) {
    if (idx < 0 || idx >= SLOT_COUNT) return;
    char key[8];
    slotKey(idx, key, sizeof(key));
    prefs.putBytes(key, &s_slots[idx], sizeof(SlotCfg));
}

void store::clearSlot(int idx) {
    if (idx < 0 || idx >= SLOT_COUNT) return;
    memset(&s_slots[idx], 0, sizeof(SlotCfg));
    saveSlot(idx);
}

float store::freq()        { return s_cfg.freq; }
uint8_t store::repeats()   { return s_cfg.repeats; }
uint8_t store::txModeRaw() { return s_cfg.txMode; }

void store::setFreq(float mhz) {
    if (mhz < RF_MIN_FREQ_MHZ) mhz = RF_MIN_FREQ_MHZ;
    if (mhz > RF_MAX_FREQ_MHZ) mhz = RF_MAX_FREQ_MHZ;
    s_cfg.freq = mhz;
    saveCfg();
}

void store::setRepeats(uint8_t r) {
    if (r < 1) r = 1;
    if (r > RF_MAX_REPEATS) r = RF_MAX_REPEATS;
    s_cfg.repeats = r;
    saveCfg();
}

void store::setTxModeRaw(uint8_t m) {
    s_cfg.txMode = m;
    saveCfg();
}

void store::factoryReset() {
    prefs.clear();
    memset(&s_slots, 0, sizeof(s_slots));
    s_cfg.magic   = CFG_MAGIC;
    s_cfg.freq    = RF_DEFAULT_FREQ_MHZ;
    s_cfg.repeats = RF_DEFAULT_REPEATS;
    s_cfg.txMode  = RF_TX_AUTO;
    saveCfg();
}
