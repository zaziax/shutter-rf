'use strict';

// 本地联调用的 MQTT broker（不依赖 Docker）。
//
// 和 server/mosquitto/mosquitto.conf 行为对齐：要求用户名/密码，账号密码取自
// 仓库根目录的 config/site.env，这样设备、服务端、broker 三边天然一致。
//
//   cd tools/dev-broker && npm install && npm start
//
// 生产环境仍然用 docker compose 里的 mosquitto —— 这个只是没有 Docker 时的替代品。

const fs = require('node:fs');
const path = require('node:path');
const net = require('node:net');
const aedes = require('aedes')();

const SITE_ENV = path.resolve(__dirname, '..', '..', 'config', 'site.env');

function readSiteEnv(file) {
  const out = {};
  if (!fs.existsSync(file)) return out;
  for (const raw of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith('#')) continue;
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    let value = line.slice(eq + 1).trim();
    if (value.length >= 2 && (value[0] === '"' || value[0] === "'") && value[value.length - 1] === value[0]) {
      value = value.slice(1, -1);
    }
    out[line.slice(0, eq).trim()] = value;
  }
  return out;
}

const site = readSiteEnv(SITE_ENV);
const PORT = Number(site.MQTT_PORT || 1883);
const USER = site.MQTT_USER || 'shutter';
const PASS = site.MQTT_PASS || '';

if (!PASS) {
  console.error('[broker] config/site.env 里没有 MQTT_PASS，无法设置认证');
  process.exit(1);
}

const ts = () => new Date().toISOString();

aedes.authenticate = (client, username, password, done) => {
  const u = username ? username.toString() : '';
  const p = password ? password.toString() : '';
  if (u === USER && p === PASS) return done(null, true);
  console.warn(ts(), `[broker] 认证失败 client=${client.id} user="${u}"`);
  const err = new Error('bad username or password');
  err.returnCode = 4; // 4 = bad user name or password
  done(err, false);
};

aedes.on('client', (c) => console.log(ts(), `[broker] 连接 ${c.id}`));
aedes.on('clientDisconnect', (c) => console.log(ts(), `[broker] 断开 ${c.id}`));
aedes.on('subscribe', (subs, c) =>
  console.log(ts(), `[broker] ${c ? c.id : '?'} 订阅 ${subs.map((s) => s.topic).join(', ')}`));
aedes.on('publish', (packet, c) => {
  if (c) return; // 只打印服务端/设备之间转发的消息，忽略 broker 自身回环
  const body = packet.payload.toString('utf8');
  console.log(ts(), `[broker] ${packet.topic} <- ${body.length > 120 ? body.slice(0, 120) + '…' : body}`);
});

const server = net.createServer(aedes.handle);
server.listen(PORT, '0.0.0.0', () => {
  console.log(ts(), `[broker] 已启动 mqtt://0.0.0.0:${PORT}  账号 ${USER}（密码来自 config/site.env）`);
});

server.on('error', (err) => {
  console.error(ts(), `[broker] 监听失败：${err.message}`);
  process.exit(1);
});

for (const sig of ['SIGINT', 'SIGTERM']) {
  process.on(sig, () => {
    console.log(ts(), `[broker] 收到 ${sig}，退出`);
    server.close();
    aedes.close();
    process.exit(0);
  });
}
