// 主机端单元测试：只验证 ev1527.cpp 的编解码，不依赖 Arduino。
// 编译运行（在 tools/host-test 目录）：
//   g++ -std=c++11 -Wall -I ..\..\firmware\include test_ev1527.cpp ..\..\firmware\src\ev1527.cpp -o test_ev1527.exe
//   .\test_ev1527.exe
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <vector>

#include "ev1527.h"

static int g_fail = 0;

static void check(bool cond, const char* what) {
    printf("%s  %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) g_fail++;
}

// 生成连续若干帧的脉冲串；jitter 为每段脉冲的随机偏差比例
static std::vector<uint16_t> makeTrain(uint32_t code, uint16_t t, int frames, float jitter) {
    std::vector<uint16_t> all;
    uint16_t frame[80];
    size_t n = ev1527Encode(code, 24, t, frame, sizeof(frame) / sizeof(frame[0]));
    if (n == 0) return all;

    for (int f = 0; f < frames; f++) {
        for (size_t i = 0; i < n; i++) {
            float d = (float)frame[i];
            if (jitter > 0.0f) {
                float r = (float)((rand() % 2001) - 1000) / 1000.0f;   // -1..1
                d *= (1.0f + jitter * r);
            }
            all.push_back((uint16_t)(d + 0.5f));
        }
    }
    return all;
}

static void roundtrip(uint32_t code, uint16_t t, const char* label) {
    std::vector<uint16_t> train = makeTrain(code, t, 3, 0.0f);
    Ev1527Frame f;
    bool ok = ev1527Decode(train.data(), train.size(), f);
    char msg[160];
    snprintf(msg, sizeof(msg), "roundtrip %s code=%06X t=%u ok=%d code=%06X frames=%u",
             label, (unsigned)code, t, (int)ok, (unsigned)f.code, (unsigned)f.frames);
    check(ok, msg);
    if (!ok) return;

    snprintf(msg, sizeof(msg), "  -> code 一致 (%06X)", (unsigned)f.code);
    check(f.code == code, msg);
    check(f.frames >= 2, "  -> 至少解出 2 帧");
    check(f.bits == 24, "  -> bits=24");

    // 时隙允许 10% 误差
    int diff = (int)f.tUs - (int)t;
    if (diff < 0) diff = -diff;
    snprintf(msg, sizeof(msg), "  -> t 误差 %d%% (%u vs %u)", diff * 100 / (int)t, f.tUs, t);
    check(diff * 100 <= (int)t * 10, msg);
}

int main() {
    srand(12345);

    // ---- 正常往返 ----
    roundtrip(0x123456, 350, "典型");
    roundtrip(0x000000, 350, "全 0");
    roundtrip(0xFFFFFF, 350, "全 1");
    roundtrip(0x800001, 350, "首尾位");
    roundtrip(0xABCDEF, 200, "短时隙 200us");
    roundtrip(0x0F0F0F, 500, "长时隙 500us");

    // ---- 时序抖动 ±25% ----
    {
        std::vector<uint16_t> train = makeTrain(0x5A5A5A, 350, 4, 0.25f);
        Ev1527Frame f;
        bool ok = ev1527Decode(train.data(), train.size(), f);
        char msg[128];
        snprintf(msg, sizeof(msg), "±25%% 抖动仍能解出 (code=%06X frames=%u)",
                 (unsigned)f.code, (unsigned)f.frames);
        check(ok && f.code == 0x5A5A5A, msg);
    }

    // ---- 单帧 ----
    {
        std::vector<uint16_t> train = makeTrain(0x112233, 350, 1, 0.0f);
        Ev1527Frame f;
        bool ok = ev1527Decode(train.data(), train.size(), f);
        check(ok && f.code == 0x112233 && f.frames == 1, "单帧也能解出，frames=1");
    }

    // ---- 噪声必须拒绝 ----
    {
        std::vector<uint16_t> noise;
        for (int i = 0; i < 200; i++) noise.push_back((uint16_t)(50 + rand() % 400));
        Ev1527Frame f;
        check(!ev1527Decode(noise.data(), noise.size(), f), "随机底噪被判为非 EV1527");
    }

    // ---- 全 0 电平（无信号） ----
    {
        std::vector<uint16_t> flat(200, 0);
        Ev1527Frame f;
        check(!ev1527Decode(flat.data(), flat.size(), f), "全零脉冲被判为非 EV1527");
    }

    // ---- 截断 ----
    {
        std::vector<uint16_t> train = makeTrain(0x123456, 350, 3, 0.0f);
        train.resize(40);
        Ev1527Frame f;
        check(!ev1527Decode(train.data(), train.size(), f), "截断的波形被拒绝");
    }

    // ---- 两种不同的码混在一起 ----
    {
        std::vector<uint16_t> a = makeTrain(0x111111, 350, 3, 0.0f);
        std::vector<uint16_t> b = makeTrain(0x222222, 350, 3, 0.0f);
        a.insert(a.end(), b.begin(), b.end());
        Ev1527Frame f;
        check(!ev1527Decode(a.data(), a.size(), f), "帧内容不一致时整体判失败");
    }

    // ---- 从帧中间开始抓（奇数个脉冲，高低电平奇偶性被打乱）----
    {
        std::vector<uint16_t> train = makeTrain(0x123456, 350, 3, 0.0f);
        train.erase(train.begin(), train.begin() + 3);
        Ev1527Frame f;
        bool ok = ev1527Decode(train.data(), train.size(), f);
        check(ok && f.code == 0x123456, "从帧中间开始抓仍能解出");
    }

    // ---- 前面混入噪声 ----
    {
        std::vector<uint16_t> train = makeTrain(0x654321, 350, 3, 0.0f);
        std::vector<uint16_t> noise;
        noise.push_back(120); noise.push_back(900); noise.push_back(260);
        noise.push_back(310); noise.push_back(1050); noise.push_back(180);
        noise.push_back(420);
        noise.insert(noise.end(), train.begin(), train.end());
        Ev1527Frame f;
        bool ok = ev1527Decode(noise.data(), noise.size(), f);
        check(ok && f.code == 0x654321, "前置噪声不影响解码");
    }

    // ---- 编码器边界 ----
    {
        uint16_t buf[8];
        check(ev1527Encode(0x123456, 24, 350, buf, 8) == 0, "容量不足时编码返回 0");
        uint16_t big[80];
        check(ev1527Encode(0x123456, 24, 350, big, 80) == 50, "24bit 编码长度 = 2 + 2*24 = 50");
    }

    printf("\n%s (失败 %d 项)\n", g_fail == 0 ? "全部通过" : "存在失败", g_fail);
    return g_fail == 0 ? 0 : 1;
}
