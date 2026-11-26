# 固件 · ESP32-C3 + CC1101

PlatformIO 工程，Arduino 框架。烧录后设备自动连 WiFi、连局域网 MQTT，网页即可控制。

## 目录

```
firmware/
├── platformio.ini          # 正常固件、独立 SPI 诊断及 native(PC 测试) 环境
├── scripts/
│   └── gen_site_config.py  # 编译前把 config/site.env 生成成 include/site_config.h
├── include/
│   ├── config.h            # 引脚、射频参数等编译期常量
│   ├── cc1101.h  ev1527.h  rf.h  store.h  hub.h
│   └── site_config.h       # 自动生成，勿手改（已在 .gitignore）
├── src/
│   ├── main.cpp            # 学习状态机、命令解析
│   ├── cc1101.cpp          # SPI 驱动、寄存器、频率
│   ├── ev1527.cpp          # 24bit 编解码
│   ├── rf.cpp              # 边沿捕获 + RMT/软件发射
│   ├── store.cpp           # NVS 存储
│   └── hub.cpp             # WiFi + MQTT
└── test/
    └── test_ev1527.cpp     # PC 上的编解码回归测试
```

## 配置：只有一个地方要改

所有现场相关的值都在仓库根目录的 **`config/site.env`**：

```ini
WIFI_SSID="你家WiFi名"       # 必须 2.4GHz，ESP32-C3 不支持 5GHz
WIFI_PASS="密码"

SERVER_HOST="10.116.0.22"    # 跑 MQTT broker / 网页服务的那台机器
WEB_PORT=8080                # 浏览器打开 http://<SERVER_HOST>:<WEB_PORT>

MQTT_HOST=""                 # 留空 = 沿用 SERVER_HOST
MQTT_PORT=1883
MQTT_USER="shutter"
MQTT_PASS="..."

DEVICE_ID="shutter-01"       # 改了要在服务端新增设备
```

每次编译前 `scripts/gen_site_config.py` 会读取它，生成 `include/site_config.h`。
代码里不出现任何现场数据，换 WiFi / 换服务器只改这一个文件，不用碰源码。

编译时终端会回显这次用的配置（密码打码），并带上网页地址：

```
[config] source = ../config/site.env
[config]   WIFI_SSID   = your-ssid
[config]   SERVER_HOST = 10.116.0.22
[config]   WIFI_PASS   = ****** (len=18)
[config]   WEB_URL     = http://10.116.0.22:8080
```

如果还是模板里的 `YOUR_xxx`，会打印 `WARNING: still placeholders`，因为这种"编译成功但连不上网"最难查。

`config/site.env` 含密码，已在 `.gitignore` 里；要从零搭建，复制 `config/site.env.example`。

## 编译与烧录

```powershell
cd firmware
pio run -e esp32c3 -t upload   # 编译并烧录
pio device monitor -b 115200   # 看日志
```

板子只有原生 USB 口（无 CH340）时用 `-e esp32c3-usb`。

## 测试

`ev1527` 编解码不依赖硬件，可以直接在 PC 上跑：

```powershell
pio test -e native
```

覆盖：连续帧往返、**带帧间静默的连发**、采集截断到 256 脉冲、从帧中间开始采集、
±20% 边沿抖动、毛刺、底噪/全零、滚动码拒识、末位被截断、相位反转、编码边界。

## 接线

| CC1101 | ESP32-C3 |
|---|---|
| VCC | 3V3（**只能 3.3V**）|
| GND | GND |
| CSN / CS | GPIO7 |
| SCK | GPIO2（IO02，板子 19 号脚）|
| MOSI / SI | GPIO3（IO03，板子 20 号脚）|
| MISO / SO / GDO1 | GPIO10（IO10，板子 21 号脚）|
| GDO0 | GPIO4（IO04，板子 28 号脚）|
| GDO2 | 不接 |

上述接线与 `include/config.h` 一致。GPIO 编号不是排针序号；CC1101 模块的
排针顺序依具体模块而定，请按 SI、SO、SCK、CSN 等信号标注接线。
MOSI 与 MISO 不交叉；GDO0 也不能替代 MISO/SO/GDO1。

## CC1101 读不到时的独立诊断

诊断只执行复位、三次 PARTNUM/VERSION 读取和 CHANNR 写入回读，随后配置并校准
芯片，留在 IDLE。不会启动 WiFi/MQTT，也不会进入射频发射状态；无需站点配置。
GDO0、GDO2 不参与这个 SPI 检测，可先断开以减少排查变量。

```powershell
pio run -e cc1101-diag -t upload
pio device monitor -b 115200
```

如果板子使用 ESP32-C3 原生 USB 串口，将环境换为 `cc1101-diag-usb`。
串口打开后按 RST，保存从 `fixed pins` 到 `[diag]` 的完整日志。

通过应包含三次一致的 `PARTNUM=0x00`、有效且一致的 `VERSION`，
四条 `CHANNR ... PASS` 和最终 `[diag] PASS`。VERSION 不强制限定为某个单一版本。

| 日志 | 含义和下一步 |
|---|---|
| `READY timeout (before SRES)` | CS 拉低后 SO 未在 10 ms 内变低。检查 CS、SO、共地及模块端 3.3 V；还不能单凭此判定模块坏。|
| `READY timeout (after SRES)` | 发送复位后未等到就绪。进一步核对 SCK、SI 和供电稳定性。|
| `ID invalid/unstable` | 就绪检查通过，但 ID 无效或不稳定。常低 SO 也能假装“就绪”；检查 SO 是否接错、短路或悬空，再核对 SI/SCK/CS。|
| `SPI register readback FAIL` | ID 初步有效，但写入回读不一致；SPI 尚未可靠，不应继续排查射频参数。|
| `[diag] PASS` | 已验证本次 SPI 双向寄存器通信；不代表天线、射频收发或遥控协议已经验证。|

检测失败时不要自动交换 GPIO 输入输出方向。断电后核对导线、焊点、模块正反面
和针脚标注，重新上电再测。诊断通过后重新烧录正常 `esp32c3` / `esp32c3-usb` 环境。

参考：[合宙板卡管脚说明](https://docs.openluat.com/esp32/esp32c3/board/)、
[TI CC1101 数据手册 §10、§19.1.2](https://www.ti.com/lit/ds/symlink/cc1101.pdf)。

天线必接：433.92MHz 用 **17cm** 导线（四分之一波长）。不接天线只有 1~2 米。

## 串口正常输出

```
=====================================
  xmodual 卷帘门控制 v1.0.0
  deviceId = shutter-01
  网页地址 = http://10.116.0.22:8080
  MQTT     = 10.116.0.22:1883
=====================================
[cc1101] SPI self-test PASS, VERSION=0x14 PARTNUM=0x00
[rf] 发射后端 = rmt
[wifi] 已连接 IP=192.168.x.x
[mqtt] 连接 mqtt://10.116.0.22:1883
[mqtt] 已连接
```

看到 `[mqtt] 已连接` 就说明设备上线了。

## 排错

| 现象 | 处理 |
|---|---|
| 编译时提示 `missing required keys` | `config/site.env` 没填全 |
| 编译时提示 `WARNING: still placeholders` | WiFi 还是模板值，改 `config/site.env` |
| 一直打印 `[wifi] 未连接，重试` | SSID/密码错，或者连了 5GHz |
| `VERSION=0x00` / `0xFF` | 通信无效；先按上面的独立诊断区分就绪超时、无效 ID、回读失败，再检查接线和供电 |
| 版本正常但发射无反应 | 把 `config.h` 的 `CC1101_IOCFG0_TX` 从 `0x2D` 改成 `0x0D` 重烧 |
| 学习一直 `decode` 失败 | 先跑 `pio test -e native` 排除解码器；再查距离/天线/是不是 EV1527 |
| 两次学到的码不一样 | 遥控器是滚动码，这套方案不支持 |

> 关于帧间静默：v1.0.0 的解码器要求每一帧的末位低电平严格是 1T/3T，
> 而真实遥控器（和本固件自己的发射）帧间留静默，静默会并入末位低电平，
> 导致除最后一帧外全部判废、`frames` 到不了 2，学习必然失败。
> 现已修复：末位只看高电平定值，低电平只要求未被采集截断。回归用例见 `test/`。
