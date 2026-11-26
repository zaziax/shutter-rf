#include "cc1101.h"
#include "config.h"

// ===========================================================================
//  软件 SPI（bit-bang）
// ---------------------------------------------------------------------------
//  为什么不用硬件 SPI：本项目的环回测试里，同一组引脚
//      软件 SPI 6/6 通过，硬件 SPI 0/6（永远读回 0x00）
//  CC1101 寄存器访问量很小，bit-bang 到 ~150kHz 完全够用。
// ===========================================================================

CC1101 radio;

namespace {

constexpr uint8_t REG_IOCFG0    = 0x02;
constexpr uint8_t REG_FREQ2     = 0x0D;
constexpr uint8_t REG_FREQ1     = 0x0E;
constexpr uint8_t REG_FREQ0     = 0x0F;
constexpr uint8_t REG_PATABLE   = 0x3E;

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

static int s_sck = PIN_CC_SCK;
static int s_mosi = PIN_CC_MOSI;
static int s_miso = PIN_CC_MISO;
static int s_cs   = PIN_CC_CS;

inline void csLow()  { digitalWrite(s_cs, LOW); }
inline void csHigh() { digitalWrite(s_cs, HIGH); }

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

void writeReg(uint8_t addr, uint8_t val) {
    csLow();
    delayMicroseconds(3);
    swXfer(addr);
    swXfer(val);
    csHigh();
    delayMicroseconds(3);
}

uint8_t readStatus(uint8_t addr) {
    csLow();
    delayMicroseconds(3);
    swXfer((uint8_t)(addr | 0xC0));
    uint8_t v = swXfer(0x00);
    csHigh();
    delayMicroseconds(3);
    return v;
}

void writeBurst(uint8_t addr, const uint8_t* buf, size_t len) {
    csLow();
    delayMicroseconds(3);
    swXfer((uint8_t)(addr | 0x40));
    for (size_t i = 0; i < len; i++) swXfer(buf[i]);
    csHigh();
    delayMicroseconds(3);
}

void strobe(uint8_t cmd) {
    csLow();
    delayMicroseconds(3);
    swXfer(cmd);
    csHigh();
    delayMicroseconds(3);
}

void hwInit() {
    pinMode(s_cs, OUTPUT);
    csHigh();
    pinMode(s_sck, OUTPUT);
    digitalWrite(s_sck, LOW);
    pinMode(s_mosi, OUTPUT);
    digitalWrite(PIN_CC_MOSI, LOW);
    pinMode(s_miso, INPUT);
    delay(20);
}

void resetChip() {
    csHigh(); delayMicroseconds(5);
    csLow();  delayMicroseconds(60);
    csHigh(); delayMicroseconds(60);
    strobe(ST_SRES);
    delayMicroseconds(300);
}

void loadConfig() {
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
        writeReg(TABLE[i][0], TABLE[i][1]);
    }
    const uint8_t pa[8] = {0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    writeBurst(REG_PATABLE, pa, sizeof(pa));
}

} // namespace

bool CC1101::begin() {
    // 实测发现模块的 SCK/MOSI/MISO 未必落在固件默认的那三个脚上，
    // 这里把 GPIO2/3/10 的所有排列都试一遍，哪个能读出 VERSION 就用哪个。
    // CS 固定 GPIO7（已实测确认），GDO0 固定 GPIO4。
    static const int cand[3] = {PIN_CC_SCK, PIN_CC_MISO, PIN_CC_MOSI};
    static const int csCand[2] = {7, 8};

    _ok = false;
    for (int k = 0; k < 2 && !_ok; k++) {
        s_cs = csCand[k];
        for (int a = 0; a < 3 && !_ok; a++) {
            for (int b = 0; b < 3 && !_ok; b++) {
                if (b == a) continue;
                int c = 3 - a - b;

                s_sck  = cand[a];
                s_mosi = cand[b];
                s_miso = cand[c];

                hwInit();
                resetChip();
                _ver = readStatus(ST_VERSION);
                _ok  = (_ver != 0x00 && _ver != 0xFF);

                LOG("[cc1101] 试 CS=%d SCK=%d MOSI=%d MISO=%d -> VERSION=0x%02X %s\n",
                    s_cs, s_sck, s_mosi, s_miso, _ver, _ok ? "<= 命中" : "");
            }
        }
    }

    if (!_ok) {
        LOG("[cc1101] SPI 自检失败（GPIO2/3/10 全排列都没有响应）\n");
        return false;
    }

    LOG("[cc1101] OK, VERSION=0x%02X PARTNUM=0x%02X "
        "(SCK=%d MOSI=%d MISO=%d, 软件 SPI)\n",
        _ver, readStatus(ST_PARTNUM), s_sck, s_mosi, s_miso);

    loadConfig();
    setFrequency(_freq);
    strobe(ST_SCAL);
    delay(2);
    return true;
}

void CC1101::setFrequency(float mhz) {
    if (mhz < RF_MIN_FREQ_MHZ) mhz = RF_MIN_FREQ_MHZ;
    if (mhz > RF_MAX_FREQ_MHZ) mhz = RF_MAX_FREQ_MHZ;
    _freq = mhz;

    uint32_t f = (uint32_t)((double)mhz * 65536.0 / 26.0 + 0.5);
    writeReg(REG_FREQ2, (uint8_t)((f >> 16) & 0xFF));
    writeReg(REG_FREQ1, (uint8_t)((f >> 8) & 0xFF));
    writeReg(REG_FREQ0, (uint8_t)(f & 0xFF));
}

void CC1101::idle() {
    strobe(ST_SIDLE);
    delayMicroseconds(300);
}

void CC1101::flush() {
    strobe(ST_SFRX);
    strobe(ST_SFTX);
}

void CC1101::enterRx() {
    strobe(ST_SIDLE);
    writeReg(REG_IOCFG0, CC1101_IOCFG0_RX);
    flush();
    strobe(ST_SRX);
    delay(2);
}

void CC1101::enterTx() {
    strobe(ST_SIDLE);
    writeReg(REG_IOCFG0, CC1101_IOCFG0_TX);
    strobe(ST_SFTX);
    strobe(ST_STX);
    delayMicroseconds(900);
}

int CC1101::rssiDbm() {
    int8_t raw = (int8_t)readStatus(ST_RSSI);
    return (raw / 2) - 74;
}
