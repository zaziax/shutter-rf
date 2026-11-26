#include "cc1101.h"
#include "config.h"

// ===========================================================================
//  软件 SPI（bit-bang）
// ---------------------------------------------------------------------------
//  保留软件 SPI，先验证固定接线、就绪握手和寄存器回读。
//  模式 0、MSB first；引脚只由 config.h 决定，不自动交换输入输出。
// ===========================================================================

CC1101 radio;

namespace {

constexpr uint8_t REG_IOCFG0    = 0x02;
constexpr uint8_t REG_FREQ2     = 0x0D;
constexpr uint8_t REG_FREQ1     = 0x0E;
constexpr uint8_t REG_FREQ0     = 0x0F;
constexpr uint8_t REG_PATABLE   = 0x3E;
constexpr uint8_t REG_CHANNR    = 0x0A;

constexpr uint8_t ST_VERSION    = 0x31;
constexpr uint8_t ST_PARTNUM    = 0x30;
constexpr uint8_t ST_RSSI       = 0x34;

constexpr uint8_t ST_SRES       = 0x30;
constexpr uint8_t ST_SCAL       = 0x33;
constexpr uint8_t ST_SRX        = 0x34;
constexpr uint8_t ST_STX        = 0x35;
constexpr uint8_t ST_SIDLE      = 0x36;
constexpr uint8_t ST_SFRX       = 0x3A;
constexpr uint8_t ST_SFTX       = 0x3B;

constexpr int s_sck  = PIN_CC_SCK;
constexpr int s_mosi = PIN_CC_MOSI;
constexpr int s_miso = PIN_CC_MISO;
constexpr int s_cs   = PIN_CC_CS;
constexpr uint32_t READY_TIMEOUT_US = 10000;
static_assert(s_sck != s_mosi && s_sck != s_miso && s_sck != s_cs &&
              s_mosi != s_miso && s_mosi != s_cs && s_miso != s_cs,
              "CC1101 SPI pins must be distinct");
static_assert(PIN_CC_GDO0 != s_sck && PIN_CC_GDO0 != s_mosi &&
              PIN_CC_GDO0 != s_miso && PIN_CC_GDO0 != s_cs,
              "CC1101 GDO0 must not share an SPI pin");

inline void csLow()  { digitalWrite(s_cs, LOW); }
inline void csHigh() { digitalWrite(s_cs, HIGH); }

void deselect() {
    csHigh();
    delayMicroseconds(3);
}

bool waitReady(const char* phase) {
    const uint32_t start = micros();
    while (digitalRead(s_miso) != LOW) {
        if ((uint32_t)(micros() - start) >= READY_TIMEOUT_US) {
            deselect();
            LOG("[cc1101] READY timeout (%s): SO/MISO stayed HIGH, CS=%d MISO=%d\n",
                phase, s_cs, s_miso);
            return false;
        }
        delayMicroseconds(1);
    }
    return true;
}

bool selectChip() {
    csLow();
    delayMicroseconds(3);
    return waitReady("select");
}

uint8_t swXfer(uint8_t out) {
    uint8_t in = 0;
    for (int i = 7; i >= 0; i--) {
        digitalWrite(s_mosi, ((out >> i) & 1) ? HIGH : LOW);
        delayMicroseconds(3);
        digitalWrite(s_sck, HIGH);
        delayMicroseconds(3);
        in = (uint8_t)((in << 1) | (digitalRead(s_miso) ? 1 : 0));
        delayMicroseconds(1);
        digitalWrite(s_sck, LOW);
        delayMicroseconds(3);
    }
    return in;
}

bool writeReg(uint8_t addr, uint8_t val) {
    if (!selectChip()) return false;
    swXfer(addr);
    swXfer(val);
    deselect();
    return true;
}

bool readByte(uint8_t header, uint8_t& value) {
    if (!selectChip()) return false;
    swXfer(header);
    value = swXfer(0x00);
    deselect();
    return true;
}

bool readStatus(uint8_t addr, uint8_t& value) {
    // 0x30..0x3D 的状态寄存器必须同时设置 READ 和 BURST 位。
    return readByte((uint8_t)(addr | 0xC0), value);
}

bool readReg(uint8_t addr, uint8_t& value) {
    return readByte((uint8_t)(addr | 0x80), value);
}

bool writeBurst(uint8_t addr, const uint8_t* buf, size_t len) {
    if (!selectChip()) return false;
    swXfer((uint8_t)(addr | 0x40));
    for (size_t i = 0; i < len; i++) swXfer(buf[i]);
    deselect();
    return true;
}

bool strobe(uint8_t cmd) {
    if (!selectChip()) return false;
    swXfer(cmd);
    deselect();
    return true;
}

void hwInit() {
    pinMode(s_cs, OUTPUT);
    csHigh();
    pinMode(s_sck, OUTPUT);
    digitalWrite(s_sck, LOW);
    pinMode(s_mosi, OUTPUT);
    digitalWrite(s_mosi, LOW);
    pinMode(s_miso, INPUT);
    delay(20);
}

bool resetChip() {
    // TI CC1101 datasheet §19.1.2: SCLK=1, SI=0, CS pulse,
    // 等 SO 就绪后发送 SRES；保持 CS 低直到复位完成。
    digitalWrite(s_sck, HIGH);
    digitalWrite(s_mosi, LOW);
    csHigh(); delayMicroseconds(5);
    csLow();  delayMicroseconds(60);
    csHigh(); delayMicroseconds(60);
    csLow();
    if (!waitReady("before SRES")) {
        digitalWrite(s_sck, LOW);
        return false;
    }
    digitalWrite(s_sck, LOW);
    swXfer(ST_SRES);
    delayMicroseconds(10);
    if (!waitReady("after SRES")) return false;
    deselect();
    return true;
}

bool verifySpi() {
    uint8_t saved = 0;
    if (!readReg(REG_CHANNR, saved)) return false;
    // 在 IDLE 下测试可读写寄存器，覆盖常高、常低及位线故障。
    const uint8_t patterns[] = {0x55, 0xAA, 0x00, 0xFF};
    bool passed = true;
    for (uint8_t expected : patterns) {
        uint8_t actual = 0;
        if (!writeReg(REG_CHANNR, expected) || !readReg(REG_CHANNR, actual)) {
            passed = false;
            break;
        }
        LOG("[cc1101] CHANNR write=0x%02X read=0x%02X %s\n",
            expected, actual, actual == expected ? "PASS" : "FAIL");
        if (actual != expected) {
            passed = false;
            break;
        }
    }
    uint8_t restored = 0;
    const bool restoredOk = writeReg(REG_CHANNR, saved) &&
                           readReg(REG_CHANNR, restored) && restored == saved;
    if (!restoredOk) LOG("[cc1101] CHANNR restore failed\n");
    return passed && restoredOk;
}

#ifdef CC1101_DIAGNOSTIC
int sampleMiso(uint8_t mode) {
    // 只切换输入弱上/下拉，不把模块 SO 配成 ESP 的输出。
    pinMode(s_miso, mode);
    delayMicroseconds(200);
    int highCount = 0;
    for (int i = 0; i < 32; ++i) {
        if (digitalRead(s_miso) == HIGH) ++highCount;
        delayMicroseconds(7);
    }
    return highCount;
}

void diagnoseInvalidId() {
    LOG("[diag] Extra checks after invalid ID; radio remains unavailable\n");
    deselect();
    digitalWrite(s_sck, LOW);
    digitalWrite(s_mosi, LOW);
    int highUp = sampleMiso(INPUT_PULLUP);
    int highDown = sampleMiso(INPUT_PULLDOWN);
    pinMode(s_miso, INPUT_PULLUP);
    csLow();
    delay(10);
    int selectedUp = sampleMiso(INPUT_PULLUP);
    deselect();
    pinMode(s_miso, INPUT);
    LOG("[diag] MISO CS=HIGH pull=UP   high=%d/32\n", highUp);
    LOG("[diag] MISO CS=HIGH pull=DOWN high=%d/32\n", highDown);
    LOG("[diag] MISO CS=LOW  pull=UP   high=%d/32 (after 10ms)\n", selectedUp);

    // TI 数据手册的复位值；这里只打印，不把失效的 ID 判定改为通过。
    const uint8_t defaults[][2] = {
        {0x00, 0x29}, {0x01, 0x2E}, {0x02, 0x3F},
        {0x04, 0xD3}, {0x05, 0x91}, {0x06, 0xFF},
    };
    for (const auto& reg : defaults) {
        uint8_t actual = 0;
        if (!readReg(reg[0], actual)) {
            LOG("[diag] REG 0x%02X read timed out\n", reg[0]);
            break;
        }
        LOG("[diag] REG 0x%02X actual=0x%02X reset_expected=0x%02X\n",
            reg[0], actual, reg[1]);
    }
    const bool rwOk = verifySpi();
    LOG("[diag] CHANNR bidirectional test: %s (ID is still invalid)\n", rwOk ? "PASS" : "FAIL");

    // 浮空输入有时被读成 0；弱上拉后再次读取可提供额外证据。
    pinMode(s_miso, INPUT_PULLUP);
    uint8_t ver = 0;
    const bool readOk = readStatus(ST_VERSION, ver);
    deselect();
    pinMode(s_miso, INPUT);
    if (readOk) LOG("[diag] VERSION with MISO pull-up=0x%02X\n", ver);
    else LOG("[diag] VERSION with MISO pull-up: READY timeout\n");
}
#endif

bool loadConfig() {
    static const uint8_t TABLE[][2] = {
        {0x00, 0x0D}, {0x01, 0x2E}, {0x02, 0x0D}, {0x03, 0x47},
        {0x04, 0xD3}, {0x05, 0x91}, {0x06, 0xFF}, {0x07, 0x00},
        {0x08, 0x32}, {0x09, 0x00}, {0x0A, 0x00}, {0x0B, 0x06},
        {0x0C, 0x00}, {0x10, 0x28}, {0x11, 0x00}, {0x12, 0x30},
        {0x13, 0x00}, {0x14, 0x00}, {0x15, 0x00}, {0x16, 0x07},
        {0x17, 0x30}, {0x18, 0x18}, {0x19, 0x16}, {0x1A, 0x1C},
        {0x1B, 0xC7}, {0x1C, 0x00}, {0x1D, 0xB2}, {0x21, 0x56},
        {0x22, 0x11}, {0x23, 0xE9}, {0x24, 0x2A}, {0x25, 0x00},
        {0x26, 0x1F}, {0x2C, 0x81}, {0x2D, 0x35}, {0x2E, 0x09},
    };
    for (size_t i = 0; i < sizeof(TABLE) / sizeof(TABLE[0]); i++) {
        if (!writeReg(TABLE[i][0], TABLE[i][1])) return false;
    }
    const uint8_t pa[8] = {0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    return writeBurst(REG_PATABLE, pa, sizeof(pa));
}

} // namespace

bool CC1101::begin() {
    _ok = false;
    _ver = 0;
    LOG("[cc1101] fixed pins: CS=%d SCK=%d MOSI=%d MISO=%d, software SPI mode 0\n",
        s_cs, s_sck, s_mosi, s_miso);
    hwInit();
    if (!resetChip()) return false;

    for (int attempt = 0; attempt < 3; ++attempt) {
        uint8_t part = 0xFF, ver = 0;
        if (!readStatus(ST_PARTNUM, part) || !readStatus(ST_VERSION, ver)) return false;
        LOG("[cc1101] ID %d/3: PARTNUM=0x%02X VERSION=0x%02X\n", attempt + 1, part, ver);
        if (part != 0x00 || ver == 0x00 || ver == 0xFF || (attempt > 0 && ver != _ver)) {
            LOG("[cc1101] ID invalid/unstable: check power, CS/SCK/SI/SO wiring\n");
#ifdef CC1101_DIAGNOSTIC
            diagnoseInvalidId();
#endif
            return false;
        }
        _ver = ver;
    }
    if (!verifySpi()) {
        LOG("[cc1101] SPI register readback FAIL\n");
        return false;
    }
    if (!loadConfig()) return false;
    _ok = true;
    setFrequency(_freq);
    if (!_ok) return false;
    _ok = strobe(ST_SCAL);
    delay(2);
    if (_ok) LOG("[cc1101] SPI self-test PASS, VERSION=0x%02X PARTNUM=0x00\n", _ver);
    return _ok;
}

void CC1101::setFrequency(float mhz) {
    if (mhz < RF_MIN_FREQ_MHZ) mhz = RF_MIN_FREQ_MHZ;
    if (mhz > RF_MAX_FREQ_MHZ) mhz = RF_MAX_FREQ_MHZ;
    _freq = mhz;
    if (!_ok) return;

    uint32_t f = (uint32_t)((double)mhz * 65536.0 / 26.0 + 0.5);
    _ok = writeReg(REG_FREQ2, (uint8_t)((f >> 16) & 0xFF)) &&
          writeReg(REG_FREQ1, (uint8_t)((f >> 8) & 0xFF)) &&
          writeReg(REG_FREQ0, (uint8_t)(f & 0xFF));
}

void CC1101::idle() {
    if (!_ok) return;
    _ok = strobe(ST_SIDLE);
    delayMicroseconds(300);
}

void CC1101::flush() {
    if (!_ok) return;
    _ok = strobe(ST_SFRX) && strobe(ST_SFTX);
}

void CC1101::enterRx() {
    if (!_ok) return;
    _ok = strobe(ST_SIDLE) && writeReg(REG_IOCFG0, CC1101_IOCFG0_RX);
    flush();
    if (_ok) _ok = strobe(ST_SRX);
    delay(2);
}

void CC1101::enterTx() {
    if (!_ok) return;
    _ok = strobe(ST_SIDLE) && writeReg(REG_IOCFG0, CC1101_IOCFG0_TX) &&
          strobe(ST_SFTX) && strobe(ST_STX);
    delayMicroseconds(900);
}

int CC1101::rssiDbm() {
    if (!_ok) return -127;
    uint8_t raw = 0;
    _ok = readStatus(ST_RSSI, raw);
    return _ok ? ((int8_t)raw / 2) - 74 : -127;
}
