'use strict';

// 环境变量读取与校验。缺省值只在开发时兜底，部署必须改密码和密钥。

const path = require('node:path');
const crypto = require('node:crypto');

// 读取 server/.env；docker 里没有这个文件，直接用容器环境变量
require('dotenv').config();

function readInt(name, fallback, min, max) {
  const raw = process.env[name];
  if (raw === undefined || String(raw).trim() === '') return fallback;
  const value = Number(raw);
  if (!Number.isInteger(value) || value < min || value > max) {
    console.error(`[config] ${name}="${raw}" 不合法，应为 ${min}–${max} 的整数`);
    process.exit(1);
  }
  return value;
}

function readText(name, fallback) {
  const raw = process.env[name];
  if (raw === undefined || String(raw).trim() === '') return fallback;
  return String(raw).trim();
}

const port = readInt('PORT', 8080, 1, 65535);
const ackTimeoutMs = readInt('ACK_TIMEOUT_MS', 3000, 500, 60000);
// 超过这么久没收到心跳就按离线算（覆盖遗嘱丢失、broker 重启丢 retained 的情况）
const staleMs = readInt('DEVICE_STALE_MS', 90000, 10000, 3600000);

let adminPassword = readText('ADMIN_PASSWORD', '');
if (!adminPassword) {
  adminPassword = 'change-me';
  console.warn('[config] 未设置 ADMIN_PASSWORD，暂用默认密码 change-me，请尽快修改');
}

let sessionSecret = readText('SESSION_SECRET', '');
if (!sessionSecret) {
  // 随机生成的密钥会让重启后所有登录 token 失效
  sessionSecret = crypto.randomBytes(32).toString('hex');
  console.warn('[config] 未设置 SESSION_SECRET，已随机生成；重启后需要重新登录');
}

const mqttUrl = readText('MQTT_URL', 'mqtt://127.0.0.1:1883');
try {
  const parsed = new URL(mqttUrl);
  if (!['mqtt:', 'mqtts:', 'ws:', 'wss:'].includes(parsed.protocol)) {
    throw new Error('协议必须是 mqtt://（局域网明文）');
  }
} catch (err) {
  console.error(`[config] MQTT_URL="${mqttUrl}" 不合法：${err.message}`);
  process.exit(1);
}

const dbPath = path.resolve(process.cwd(), readText('DB_PATH', './data/shutter.db'));

// 日志里绝不能出现 broker 密码：mqtt://user:pass@host 打出去就等于把密码写进
// journald / docker logs / 屏幕截图。只保留主机端口。
function redactUrl(raw) {
  try {
    const u = new URL(raw);
    if (u.password) u.password = '***';
    return u.toString();
  } catch (err) {
    return '<invalid mqtt url>';
  }
}

module.exports = Object.freeze({
  port,
  adminPassword,
  sessionSecret,
  mqttUrl,
  mqttUrlForLog: redactUrl(mqttUrl),
  dbPath,
  ackTimeoutMs,
  staleMs,
  // 登录 token 有效期：7 天
  tokenTtlMs: 7 * 24 * 60 * 60 * 1000
});
