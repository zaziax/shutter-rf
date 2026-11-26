# 卷帘门射频网关 · 局域网通信契约 v1

设备（ESP32-C3 + CC1101）与局域网内的服务端通过 **明文 MQTT** 通信，网页由服务端提供。
没有 TLS、没有证书、没有命令签名——因为整条链路都在你自己的局域网里。

---

## 1. 传输

| 项 | 取值 |
|---|---|
| 协议 | MQTT 3.1.1，**明文** |
| 端口 | `1883` |
| clientId | `{deviceId}` |
| username | MQTT 设备账号，默认 `shutter`（与 `config/site.env` 的 `MQTT_USER` 一致） |
| 密码 | `config/site.env` 的 `MQTT_PASS`，须与 broker 密码文件一致 |
| Keepalive | 15 s |
| 遗嘱 (LWT) | `shutter/v1/{id}/state` ← `{"online":false}`，QoS1，retain |

设备断电不会发 FIN，broker 只能等 keepalive 超时（1.5 × 15 s ≈ 22 s）才判定掉线并发布遗嘱；
服务端另有 90 s 心跳兜底（`DEVICE_STALE_MS`），覆盖 broker 重启丢 retained、遗嘱丢失等情况。

设备主动外连 broker，因此家里路由器不需要端口映射；broker 就跑在局域网某台机器上。

---

## 2. Topic

| Topic | 方向 | QoS | Retain |
|---|---|---|---|
| `shutter/v1/{id}/state` | 设备 → 服务端 | 1 | 是 |
| `shutter/v1/{id}/event` | 设备 → 服务端 | 1 | 否 |
| `shutter/v1/{id}/ack`   | 设备 → 服务端 | 1 | 否 |
| `shutter/v1/{id}/cmd`   | 服务端 → 设备 | 1 | 否 |

槽位固定三个：`open`（开）、`stop`（停）、`close`（关）。显示名由服务端决定，设备只存射频参数。

---

## 3. 上行 JSON

### state（心跳，30 s 一次 + 变化时立即发）

```json
{
  "online": true, "ts": 1732000000, "fw": "1.0.0",
  "ip": "192.168.1.50", "rssi": -63, "uptime": 3600,
  "freq": 433.92, "radio": "ok", "ver": 20, "tx": "rmt",
  "slots": [
    {"id": "open",  "learned": true,  "code": "1A2B3C", "t": 352},
    {"id": "stop",  "learned": false},
    {"id": "close", "learned": true,  "code": "1A2B3D", "t": 351}
  ]
}
```

`ts` 为设备 millis 秒（无 NTP），只用于排序，不要当真实时间。

### event

| type | 附加字段 |
|---|---|
| `boot` | `fw`, `radio`, `ver` |
| `learned` | `slot`, `code`, `bits`, `t`, `rssi`, `frames` |
| `learn_failed` | `slot`, `reason`(`timeout`/`decode`/`cancel`), `raw`（可选，脉冲宽度数组） |
| `tx` | `slot`, `repeats`, `ok`, `mode` |

### ack

```json
{"cmd": "press", "ok": true, "detail": "8x rmt", "ts": 1732000000}
```

`ok:false` 时 `detail` 为：`not_learned` / `radio_fail` / `bad_cmd` / `tx_fail`。

---

## 4. 下行命令（纯文本，逗号分隔）

```
<cmd>[,<arg1>[,<arg2>]]
```

| 命令 | 示例 | 说明 |
|---|---|---|
| `press` | `press,open,8` | 发射；repeats 1–20，省略则用设备配置 |
| `learn` | `learn,open,60000` | 进入学习，等原遥控器；超时 5 000–120 000 ms |
| `cancel` | `cancel` | 取消学习，回 `learn_failed/cancel` |
| `config` | `config,433.92,8` / `config,433.92` | 改频率与重复次数，写 NVS；第二段省略则沿用设备当前值 |
| `reboot` | `reboot` | 重启 |

学习是异步的：`learn` 的 ack 只表示"已进入学习态"，结果通过 `learned` / `learn_failed` 事件返回。
`press` 是同步的：ack 在射频发射完成后才发出（约 0.3–1 s）。

---

## 5. 部署形态

```
手机/电脑浏览器
     │ HTTP
     ▼
局域网服务器 (Node.js + SQLite + MQTT broker)
     │ MQTT 1883
     ▼
ESP32-C3 + CC1101 ──433.92MHz OOK──► 卷帘门控制板
```

一台机器即可（树莓派 / NAS / 常开的 PC），docker compose 起 broker + 服务端。
