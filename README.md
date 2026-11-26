# 卷帘门射频网关（ESP32-C3 + CC1101）

用 ESP32-C3 驱动 CC1101，学习原遥控器（433.92MHz / **EV1527 固定码**），
然后通过局域网网页控制卷帘门。不上云、不依赖任何第三方服务。

```
手机/电脑浏览器
     │ HTTP
     ▼
局域网服务器（Node.js + SQLite + MQTT broker）
     │ MQTT 1883（明文，内网）
     ▼
ESP32-C3 + CC1101 ──433.92MHz OOK──► 卷帘门电机控制板
```

---

## 它到底怎么工作

卷帘门遥控器本质是一个 433.92MHz 的 OOK 发射器：按下时反复发送同一帧
"20bit 地址 + 4bit 按键" 的固定码（EV1527），编码方式是脉冲宽度调制：

| 元素 | 波形 |
|---|---|
| 同步头 | 高 1T + 低 31T |
| bit 1 | 高 3T + 低 1T |
| bit 0 | 高 1T + 低 3T |

T 通常 250–400µs。CC1101 在这里**不用它的数据包引擎**，只当"可编程射频口"：

- **收**：配成异步串行模式，GDO0 引脚直接输出解调后的原始电平 → ESP 用 GPIO 中断量脉冲宽度
- **发**：同样异步模式，GDO0 变成数据输入脚 → ESP 拉高/拉低控制载波通断

所以编解码全在固件里，CC1101 退化成"射频开关"。这是抓 EV1527 唯一可行的方法。

**学习方法**：进入学习态后按一下原遥控器 → 抓 256 个边沿 → 找最长低电平（31T 同步头）
反推 T → 校验 24 个 bit 的 1T/3T 比例 → 存进 NVS。
**发送**：按学到的 code + T 重新生成干净波形，连发 8 帧（约 0.5 秒）。
原遥控器是**按一下就走完全程**的，连发只是为了接收端可靠收到，不是"长按"，也不需要按住。

---

## 目录

```
shutter-rf/
├── config/site.env          # ★ 唯一需要改的地方：WiFi / 服务器 / MQTT / 设备号
├── protocol/PROTOCOL.md     # 设备 ↔ 局域网服务端的通信契约
├── firmware/                # PlatformIO 工程（ESP32-C3，Arduino 框架）
│   ├── platformio.ini
│   ├── include/
│   ├── scripts/             # 编译前从 site.env 生成配置头文件
│   ├── src/
│   └── test/                # PC 上的编解码回归测试
├── server/                  # 局域网服务端（Node.js + 网页控制台）
└── deploy/                  # 一键部署 / 验收脚本
```

---

## 硬件

### 物料

| 件 | 说明 |
|---|---|
| ESP32-C3 开发板 | 如 ESP32-C3-DevKitM-1 / 合宙 C3 / WeAct C3 |
| CC1101 模块 | 8 脚，433MHz 版本，**必须带天线**（17cm 导线即可，否则只有 1~2 米） |
| 杜邦线 | 7 根 |

### 接线

| CC1101 | ESP32-C3 | 备注 |
|---|---|---|
| VCC | 3V3 | **只能 3.3V，5V 会烧** |
| GND | GND | |
| CSN (CS) | GPIO7 | |
| SCK | GPIO4 | |
| MOSI (SI) | GPIO6 | |
| MISO (SO) | GPIO5 | |
| GDO0 | GPIO3 | 关键脚，收发都靠它 |
| GDO2 | 不接 | 本固件不用 |

> 丝印两种写法：`CSN/SCK/MOSI/MISO` 或 `CS/SCK/SI/SO`，一一对应。

供电注意：CC1101 发射瞬间约 30mA，ESP32-C3 开 WiFi 峰值约 350mA，
请用能提供 500mA 的 3.3V 源，别用开发板上的小 LDO 硬扛。

---

## 编译与烧录

先把 `config\site.env` 改好（WiFi 账号密码、服务器 IP、网页端口、设备号），
这是**设备侧唯一需要改的文件**：

```powershell
cd C:\aiworkspace\deepseekharness\platformio\shutter-rf-main\shutter-rf\firmware

pio run -e esp32c3 -t upload          # 编译并烧录
pio device monitor -b 115200          # 看日志
```

编译时会自动把 `config\site.env` 生成成 `include\site_config.h`，并回显当前配置（密码打码）。
换 WiFi、换服务器地址只需要改 `site.env` 再烧一次，不用碰任何源码。
如果还是模板里的 `YOUR_xxx`，编译时会打印 `WARNING: still placeholders`。

如果你的板子只有原生 USB 口（没有 CH340），用 `-e esp32c3-usb`。

在 VSCode 里也可以直接点 PlatformIO 的 Build / Upload 按钮。

### 跑测试（不需要硬件）

```powershell
pio test -e native
```

覆盖 EV1527 编解码的各种真实形状：连续帧、带帧间静默的连发、采集截断、边沿抖动、
毛刺、底噪、滚动码拒识等。改动解码器前后都该跑一遍。

---

## 启动

三部分：broker、服务端、固件。

### 0. 配置在哪

| 文件 | 放什么 |
|---|---|
| `config/site.env` | 设备侧：WiFi、服务器 IP、网页端口、MQTT 账号密码、设备号 |
| `server/.env` | 服务端：`ADMIN_PASSWORD`、`SESSION_SECRET`、`MQTT_URL` |

两边只共享一件事：**MQTT 密码必须一致**（`deploy.sh` 会检查并告警）。

### 1. MQTT broker

**A. 生产：Docker + mosquitto**

```bash
cd server
docker compose -p shutter-rf up -d --build
```

或直接用一键脚本 `bash deploy/deploy.sh`（缺 `server/.env` 时会自动生成并打印密码）。

**B. 本机联调：不用 Docker**

`tools/dev-broker` 是纯 JS 的 aedes broker，账号密码直接读 `config/site.env`：

```powershell
cd tools\dev-broker
npm install          # 只有第一次
npm start            # 监听 0.0.0.0:1883
```

### 2. 服务端

```powershell
cd server
npm install          # 只有第一次
# 在 server/.env 里填 ADMIN_PASSWORD / SESSION_SECRET / MQTT_URL
npm start            # 打开 http://<本机IP>:8080
```

登录密码就是 `server/.env` 里的 `ADMIN_PASSWORD`，第一次请改掉。
`SESSION_SECRET` 不填会随机生成，代价是服务端重启后需要重新登录。

### 3. 固件

```powershell
cd C:\aiworkspace\deepseekharness\platformio\shutter-rf-main\shutter-rf\firmware
# 先改 config\site.env：WiFi 账号密码、服务器 IP、DEVICE_ID
pio run -e esp32c3 -t upload
pio device monitor -b 115200
```

烧录后串口出现 `[mqtt] 已连接` 即设备上线，刷新网页即可看到状态。

---

## 使用流程

1. 烧好固件，串口看到 `[mqtt] 已连接` 即设备上线。
2. 打开网页 → 登录 → 选设备。
3. 对任意一个槽位点「学习」→ 页面进入等待 → **按一下原遥控器**（对着 CC1101，1 米内）。
4. 看到「学习成功」并显示 24bit 码，说明抓到了。
5. 三个槽位分别学一遍（开 / 停 / 关）。
6. 点大按钮测试，门应该会动。**点一下就行，不用按住**——门会自己走完全程。

---

## 排错

| 现象 | 原因 / 处理 |
|---|---|
| 串口 `VERSION=0x00` 或 `0xFF` | SPI 接线错，或模块供电不足 |
| `VERSION` 正常但发射没反应 | 大概率 GDO0 方向寄存器问题：把 `config.h` 里 `CC1101_IOCFG0_TX` 从 `0x2D` 改成 `0x0D` 重烧 |
| 学习一直 `decode` 失败 | 距离太远/没接天线；或不是 EV1527（把 `raw` 数组发我看） |
| 学到的码每次都不一样 | 你的遥控器是滚动码（HCS301），这套方案不支持 |
| 门有反应但要按好几次 | 加大 `repeats`（`config,433.92,12`），或换个发射后端 |
| 发射距离只有 1 米 | 没接天线 |

## 已知限制

- **滚动码遥控器无法学习**：这是它的安全设计。确认固定码的方法——连按两次学习，
  如果两次抓到的 24bit 码不同，就是滚动码。
- 只支持 EV1527 这类"脉冲宽度编码"的固定码；PT2262 的 12 位三态编码需要改解码器。
- 服务端和网页是局域网 HTTP，没有做 HTTPS。局域网内谁都能打开网页。

## 安全提醒

这是能开门的设备。当前实现对命令**没有签名**，任何能连上 broker 或打开网页的人都能开门。
仅建议在可信内网使用；如果要更严，至少给 broker 加上账号密码，并给网页加访问口令。
