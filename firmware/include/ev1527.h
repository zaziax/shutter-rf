#pragma once
#include <stdint.h>
#include <stddef.h>

// EV1527 / 学习码 编解码
//   帧结构: 同步头 H(1T) + L(31T)，随后 24 bit，MSB first
//   bit 1 = H(3T) + L(1T)
//   bit 0 = H(1T) + L(3T)
// 脉冲数组约定：以高电平开始，高低交替，单位为 µs。

struct Ev1527Frame {
    bool     ok     = false;
    uint32_t code   = 0;
    uint8_t  bits   = 0;
    uint16_t tUs    = 0;     // 单位时隙
    uint8_t  frames = 0;     // 成功解出的完整帧数
};

// 从脉冲串里解出 EV1527。至少解出 1 帧即返回 true，frames 表示连续一致的帧数。
bool ev1527Decode(const uint16_t* pulses, size_t n, Ev1527Frame& out);

// 生成脉冲串（含同步头），返回脉冲个数；容量不足返回 0。
// 输出长度 = 2 + 2*bits，总是偶数，且以高电平开始。
size_t ev1527Encode(uint32_t code, uint8_t bits, uint16_t tUs,
                    uint16_t* out, size_t cap);
