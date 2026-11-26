#pragma once
#include <stdint.h>

// ===========================================================================
//  编译期常量
// ===========================================================================

#define FW_VERSION "1.0.0"

// ---------------- 引脚（合宙 ESP32-C3 核心板官方 SPI 脚位）----------------
// 按板子丝印：
//   GPIO02 = SPI_CK    -> 模块 5 (SCK)
//   GPIO03 = SPI_MOSI  -> 模块 6 (MOSI)
//   GPIO10 = SPI_MISO  -> 模块 7 (MISO/GDO1)
//   GPIO07 = SPI_CS    -> 模块 4 (CSN)
// GDO0 是无 SPI 功能的数据脚，用 GPIO04。
#define PIN_CC_SCK   2     // 板子 19 号脚（SPI_CK）
#define PIN_CC_MOSI  10    // 板子 21 号脚 <- 实测：模块 MOSI 实际接在这里
#define PIN_CC_MISO  3     // 板子 20 号脚 <- 实测：模块 MISO 实际接在这里
#define PIN_CC_CS    7     // 板子 23 号脚（SPI_CS）
#define PIN_CC_GDO0  4     // 板子 28 号脚：异步模式的数据脚，收=输出，发=输入
#define PIN_CC_GDO2  5     // 本固件不用，留作扩展

// ---------------- 射频 ----------------
#define RF_DEFAULT_FREQ_MHZ  433.92f
#define RF_MIN_FREQ_MHZ      300.0f
#define RF_MAX_FREQ_MHZ      928.0f
#define RF_DEFAULT_REPEATS   8
#define RF_MAX_REPEATS       20
#define RF_FRAME_GAP_US      9000    // 重复帧之间的静默间隔

// ---------------- CC1101 异步模式 ----------------
// IOCFG0 接收时输出解调波形；发射时作为数据输入脚。
// 某些克隆片对 0x2D 处理异常，表现为"完全没有载波"，此时改成 0x0D 再试。
#define CC1101_IOCFG0_RX     0x0D
#define CC1101_IOCFG0_TX     0x2D

// ---------------- 采集 ----------------
#define CAP_MAX_PULSES       256     // 约 5 帧 EV1527
#define CAP_SILENCE_MS       60      // 连续静默这么久认为信号结束
#define LEARN_MIN_FRAMES     2       // 至少解出几帧才认
#define LEARN_NOISE_PULSES   20      // 少于这么多脉冲认为是底噪，继续等

// ---------------- 其他 ----------------
#define STATE_INTERVAL_MS    30000
#define CMD_MAX_LEN          96

#define LOG(...) Serial.printf(__VA_ARGS__)
