# server · 局域网服务端

MQTT 桥接 + HTTP API + 网页控制台。ESP32 通过 MQTT 上报状态、接收命令，
手机浏览器访问本服务控制卷帘门。

## 目录

```
server/
├── src/              # index / config / db / mqtt / api
├── web/              # 网页（原生 HTML/CSS/JS，无框架无 CDN）
├── mosquitto/        # broker 配置（密码文件运行时生成）
├── Dockerfile
├── docker-compose.yml
└── .env.example
```

## 部署

推荐用仓库根目录的脚本，它会自动生成 `server/.env` 并打印密码：

```bash
cd shutter-rf
bash deploy/deploy.sh        # 首次部署 / 更新都是这一条
bash deploy/verify.sh        # 验收
```

服务起来后：

- 网页 `http://<IP>:18090`
- MQTT `http://<IP>:1883`，用户 `shutter`，密码在 `server/.env` 的 `MQTT_PASSWORD`

容器名 `shutter-rf-api` / `shutter-rf-mqtt`，`restart: unless-stopped`。

## 本地开发

```bash
cd server
npm install
cp .env.example .env    # 填 ADMIN_PASSWORD / SESSION_SECRET / MQTT_PASSWORD
npm start               # http://localhost:8080
```

没有 broker 也能启动 HTTP 服务，只是命令下发会返回 `mqtt_offline`。
`web/preview.html` 是纯前端预览页（假数据），不需要服务端即可看界面。

## HTTP API

除 `/api/login`、`/api/health` 外都需要 `Authorization: Bearer <token>`。

| 方法 | 路径 | 说明 |
|---|---|---|
| POST | `/api/login` | `{password}` → `{token}`（7 天） |
| GET | `/api/health` | 无需鉴权 |
| GET | `/api/devices` | 设备列表 |
| GET | `/api/devices/:id` | 详情：state + 最近 50 条事件 |
| POST | `/api/devices/:id/cmd` | `{cmd, args}` 下发命令并等 ack |
| GET | `/api/devices/:id/events?limit=` | 事件列表 |
| POST | `/api/devices` | 新增设备 |
| DELETE | `/api/devices/:id` | 删除设备 |

命令格式见仓库根目录的 [`protocol/PROTOCOL.md`](../protocol/PROTOCOL.md)。
