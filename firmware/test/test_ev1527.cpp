/**
 * ev1527 编解码回归测试（跑在 PC 上，不需要硬件）
 *
 *   pio test -e native
 *
 * 这些用例把"真机学习"里最容易出问题的形状都造了一遍：连续帧、带静默间隔的帧、
 * 采集被截断、边沿抖动、毛刺、底噪、滚动码。改解码器前后都应该跑一遍。
 */

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "ev1527.h"

static std::vector<uint16_t> frame(uint32_t code, uint16_t t) {
    uint16_t buf[64];
    size_t n = ev1527Encode(code, 24, t, buf, sizeof(buf) / sizeof(buf[0]));
    return std::vector<uint16_t>(buf, buf + n);
}

// 连发 frames 帧，帧间插入 gapUs 静默。
// 静默在物理上会并入上一帧末位的低电平，这里如实模拟。
static std::vector<uint16_t> burst(uint32_t code, uint16_t t, int frames, uint32_t gapUs) {
    auto f = frame(code, t);
    std::vector<uint16_t> out;
    for (int r = 0; r < frames; r++) {
        out.insert(out.end(), f.begin(), f.end());
        if (r + 1 < frames) {
            uint32_t v = (uint32_t)out.back() + gapUs;
            out.back() = (uint16_t)(v > 0xFFFF ? 0xFFFF : v);
        }
    }
    return out;
}

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------

// 1. 编码 -> 解码 往返（连续帧）
void test_roundtrip_contiguous(void) {
    const uint32_t codes[] = {0x123456, 0x000001, 0xFFFFFF, 0xABCDEF, 0x000000, 0x800000};
    const uint16_t ts[] = {250, 300, 350, 400};

    for (uint32_t code : codes) {
        for (uint16_t t : ts) {
            auto p = burst(code, t, 3, 0);
            Ev1527Frame f;
            TEST_ASSERT_TRUE_MESSAGE(ev1527Decode(p.data(), p.size(), f), "解不出");
            TEST_ASSERT_EQUAL_HEX32(code, f.code);
            TEST_ASSERT_EQUAL_UINT8(24, f.bits);
            TEST_ASSERT_EQUAL_UINT8(3, f.frames);
        }
    }
}

// 2. 帧间静默（真机重复发帧的常态）——回归点：
//    修之前，除最后一帧外全被判废，frames 恒等于 1，学习必然失败。
void test_frames_with_gap(void) {
    const uint32_t gaps[] = {500, 5000, 9000};
    for (uint32_t gap : gaps) {
        auto p = burst(0x13579B, 350, 8, gap);
        Ev1527Frame f;
        TEST_ASSERT_TRUE_MESSAGE(ev1527Decode(p.data(), p.size(), f), "解不出");
        TEST_ASSERT_EQUAL_HEX32(0x13579B, f.code);
        TEST_ASSERT_EQUAL_UINT8(8, f.frames);
    }
}

// 3. 采集被截断到 256 脉冲（固件 CAP_MAX_PULSES 上限）
void test_truncated_capture(void) {
    auto p = burst(0x13579B, 300, 8, 9000);
    p.resize(256);
    Ev1527Frame f;
    TEST_ASSERT_TRUE_MESSAGE(ev1527Decode(p.data(), p.size(), f), "截断后解不出");
    TEST_ASSERT_EQUAL_HEX32(0x13579B, f.code);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT8(4, f.frames);   // 要够 LEARN_MIN_FRAMES=2
}

// 4. 采集从帧中间开始
void test_capture_starts_mid_frame(void) {
    auto p = burst(0x0F1E2D, 320, 3, 0);
    std::vector<uint16_t> cut(p.begin() + 9, p.end());
    Ev1527Frame f;
    TEST_ASSERT_TRUE(ev1527Decode(cut.data(), cut.size(), f));
    TEST_ASSERT_EQUAL_HEX32(0x0F1E2D, f.code);
}

// 5. 边沿抖动 ±20%
void test_edge_jitter(void) {
    for (unsigned seed = 1; seed <= 5; seed++) {
        auto clean = burst(0x112233, 350, 3, 5000);
        srand(seed);
        std::vector<uint16_t> j;
        for (uint16_t v : clean) {
            double k = 1.0 + (rand() / (double)RAND_MAX * 2.0 - 1.0) * 0.20;
            long nv = (long)(v * k);
            if (nv < 1) nv = 1;
            if (nv > 0xFFFF) nv = 0xFFFF;
            j.push_back((uint16_t)nv);
        }
        Ev1527Frame f;
        TEST_ASSERT_TRUE(ev1527Decode(j.data(), j.size(), f));
        TEST_ASSERT_EQUAL_HEX32(0x112233, f.code);
    }
}

// 6. 毛刺不影响单位时隙估计
void test_glitch(void) {
    auto clean = burst(0x00BEEF, 350, 3, 0);
    std::vector<uint16_t> p;
    for (int i = 0; i < 6; i++) {
        p.push_back(120);
        p.push_back(120);
    }
    p.insert(p.end(), clean.begin(), clean.end());
    Ev1527Frame f;
    TEST_ASSERT_TRUE(ev1527Decode(p.data(), p.size(), f));
    TEST_ASSERT_EQUAL_HEX32(0x00BEEF, f.code);
}

// 7. 底噪 / 全零 不能误判
void test_noise_and_zeros(void) {
    srand(42);
    std::vector<uint16_t> noise;
    for (int i = 0; i < 200; i++) noise.push_back((uint16_t)(50 + rand() % 4000));

    Ev1527Frame f;
    TEST_ASSERT_FALSE(ev1527Decode(noise.data(), noise.size(), f));

    std::vector<uint16_t> zeros(200, 0);
    TEST_ASSERT_FALSE(ev1527Decode(zeros.data(), zeros.size(), f));
}

// 8. 滚动码（帧间不一致）应拒绝
void test_rolling_code_rejected(void) {
    auto a = burst(0x111111, 350, 2, 9000);
    auto b = burst(0x222222, 350, 2, 9000);
    a.insert(a.end(), b.begin(), b.end());
    Ev1527Frame f;
    TEST_ASSERT_FALSE(ev1527Decode(a.data(), a.size(), f));
}

// 9. 末位低电平被采集截断，不能算一帧
void test_truncated_last_pulse_rejected(void) {
    auto p = frame(0x2468AC, 350);
    p.back() = (uint16_t)(350 * 3 / 10);   // 只剩 0.3T
    Ev1527Frame f;
    TEST_ASSERT_FALSE(ev1527Decode(p.data(), p.size(), f));
}

// 10. 相位反转（首脉冲为低电平）
void test_phase_inverted(void) {
    auto s = burst(0x0A0B0C, 350, 3, 0);
    std::vector<uint16_t> inv(s.begin() + 1, s.end());
    Ev1527Frame f;
    TEST_ASSERT_TRUE(ev1527Decode(inv.data(), inv.size(), f));
    TEST_ASSERT_EQUAL_HEX32(0x0A0B0C, f.code);
}

// 11. 编码边界
void test_encode_bounds(void) {
    uint16_t buf[80];
    TEST_ASSERT_EQUAL_UINT32(50, ev1527Encode(0xABCDEF, 24, 5, buf, 80));  // T 被夹到 80us
    TEST_ASSERT_EQUAL_UINT32(0, ev1527Encode(0xABCDEF, 0, 350, buf, 80));
    TEST_ASSERT_EQUAL_UINT32(0, ev1527Encode(0xABCDEF, 33, 350, buf, 80));
    TEST_ASSERT_EQUAL_UINT32(0, ev1527Encode(0xABCDEF, 24, 350, buf, 10));
}

// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_roundtrip_contiguous);
    RUN_TEST(test_frames_with_gap);
    RUN_TEST(test_truncated_capture);
    RUN_TEST(test_capture_starts_mid_frame);
    RUN_TEST(test_edge_jitter);
    RUN_TEST(test_glitch);
    RUN_TEST(test_noise_and_zeros);
    RUN_TEST(test_rolling_code_rejected);
    RUN_TEST(test_truncated_last_pulse_rejected);
    RUN_TEST(test_phase_inverted);
    RUN_TEST(test_encode_bounds);
    return UNITY_END();
}
