#pragma once
#include <Arduino.h>

// CC1101 驱动（基于 SmartRC-CC1101-Driver-Lib）
//   只保留本固件需要的能力：初始化、频率、OOK 异步串行收发切换、RSSI
class CC1101 {
public:
    bool    begin();
    bool    ok()      const { return _ok; }
    uint8_t version() const { return _ver; }

    void  setFrequency(float mhz);
    float frequency() const { return _freq; }

    void enterRx();     // OOK 接收，GDO0 输出解调波形
    void enterTx();     // OOK 发射，GDO0 作为数据输入
    void idle();
    void flush();       // 清空收发 FIFO

    int rssiDbm();      // 当前 RSSI，dBm

private:
    bool    _ok   = false;
    uint8_t _ver  = 0;
    float   _freq = 433.92f;

    void configure();   // 异步 OOK 参数
};

extern CC1101 radio;
