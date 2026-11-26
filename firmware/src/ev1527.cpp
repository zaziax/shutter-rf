#include "ev1527.h"
#include <string.h>

// 1T / 3T 的判别窗口。EV1527 接收端的容差通常 ±25%，这里给到 ±45% 仍然安全，
// 因为 1T 与 3T 之间隔了整整一倍。
static int classify(uint16_t v, uint16_t t) {
    if (v == 0) return -1;
    float r = (float)v / (float)t;
    if (r >= 0.45f && r <= 1.90f) return 0;   // 1T
    if (r >= 2.20f && r <= 4.50f) return 1;   // 3T
    return -1;
}

static void sortAsc(uint16_t* a, size_t n) {
    for (size_t i = 1; i < n; i++) {
        uint16_t key = a[i];
        size_t j = i;
        while (j > 0 && a[j - 1] > key) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = key;
    }
}

// 估计单位时隙 T。
//
// 两个坑：
//  1. 不能取最小值——底噪毛刺会把它拉到远小于 1T（实测 120µs 的毛刺会让解码全废）。
//  2. 不能取平均——1T 和 3T 差不多各占一半，平均值没有物理意义。
//
// 关键性质：EV1527 每个 bit 恰好贡献一个 1T 和一个 3T，
// 所以 1T 脉冲永远占约一半。取 25 分位数必定落在 1T 簇内，
// 再在该值附近求平均，就得到 1T 的中心，毛刺被自然排除。
static uint16_t estimateUnit(const uint16_t* d, size_t n) {
    uint16_t tmp[256];
    size_t m = 0;
    for (size_t i = 0; i < n && m < 256; i++) {
        uint16_t v = d[i];
        if (v < 80 || v > 20000) continue;
        tmp[m++] = v;
    }
    if (m < 10) return 0;

    sortAsc(tmp, m);

    const uint32_t s0 = tmp[m / 4];   // 1T 簇的下四分位
    if (s0 == 0) return 0;

    const uint32_t lo = s0 * 6 / 10;
    const uint32_t hi = s0 * 15 / 10;
    uint32_t sum = 0;
    uint32_t cnt = 0;
    for (size_t i = 0; i < m; i++) {
        if (tmp[i] >= lo && tmp[i] <= hi) {
            sum += tmp[i];
            cnt++;
        }
    }
    if (cnt == 0) return (uint16_t)s0;
    return (uint16_t)(sum / cnt);
}

bool ev1527Decode(const uint16_t* d, size_t n, Ev1527Frame& out) {
    out = Ev1527Frame();

    // 一帧最短 2 + 2*24 个脉冲
    if (d == nullptr || n < 50) return false;

    uint16_t t = estimateUnit(d, n);
    if (t < 80) return false;

    uint8_t  frames = 0;
    uint32_t code   = 0;
    uint32_t tSum   = 0;
    uint8_t  tCount = 0;

    const size_t need = 2u * 24u;

    for (size_t i = 0; i + 1 < n; i++) {
        // 同步头必须是拉长的低电平（标称 31T）
        if ((uint32_t)d[i] < (uint32_t)t * 15u) continue;
        // 它前面应该是 1T 的短高电平；越界时（抓到帧中间）跳过检查
        if (i > 0 && d[i - 1] > (uint32_t)t * 2u) continue;
        if (i + 1 + need > n) break;

        uint32_t acc  = 0;
        bool     good = true;
        for (int b = 0; b < 24; b++) {
            uint16_t hi = d[i + 1 + 2 * b];
            uint16_t lo = d[i + 2 + 2 * b];
            int ch = classify(hi, t);
            int cl = classify(lo, t);

            if (b == 23) {
                // 帧尾特例：最后一比特的低电平会和"帧间静默"合并，变成任意长度的超长低电平。
                // 真实遥控器重复发帧时必然如此（本固件发射也留 RF_FRAME_GAP_US 间隔）。
                // 严格按 1T/3T 判定会把除最后一帧外全部判废，frames 永远到不了 2，
                // 学习就表现为"decode 失败"。
                //
                // 编码是互补的（1T 高配 3T 低，3T 高配 1T 低），所以末位只看高电平定值；
                // 低电平只要求不是被采集截断的（>= 1T）即可。
                // 注意不能只处理 cl < 0：静默较短时它可能正好落进 3T 窗口，
                // 造成 ch == cl 而被误判——那种情况同样必须放行。
                if (ch < 0 || (uint32_t)lo < (uint32_t)t) {
                    good = false;
                    break;
                }
            } else if (ch < 0 || cl < 0 || ch == cl) {
                good = false;
                break;
            }
            acc = (acc << 1) | (uint32_t)(ch == 1 ? 1 : 0);
        }
        if (!good) continue;

        if (frames == 0) {
            code = acc;
            frames = 1;
            tSum = t;
            tCount = 1;
        } else if (acc == code) {
            frames++;
            tSum += t;
            if (tCount < 255) tCount++;
        } else {
            // 帧与帧之间不一致 —— 不是固定码，整体判失败
            return false;
        }
    }

    if (frames == 0) return false;

    out.ok     = true;
    out.code   = code;
    out.bits   = 24;
    out.tUs    = (uint16_t)(tSum / tCount);
    out.frames = frames;
    return true;
}

size_t ev1527Encode(uint32_t code, uint8_t bits, uint16_t tUs,
                    uint16_t* out, size_t cap) {
    if (out == nullptr || bits == 0 || bits > 32) return 0;
    size_t need = (size_t)2 + (size_t)2 * bits;
    if (cap < need) return 0;
    if (tUs < 80) tUs = 80;

    size_t n = 0;
    out[n++] = tUs;                  // 同步头 高 1T
    out[n++] = (uint16_t)(tUs * 31); // 同步头 低 31T

    for (int b = (int)bits - 1; b >= 0; b--) {
        bool one = ((code >> b) & 1u) != 0;
        out[n++] = one ? (uint16_t)(tUs * 3) : tUs;
        out[n++] = one ? tUs : (uint16_t)(tUs * 3);
    }
    return n;
}
