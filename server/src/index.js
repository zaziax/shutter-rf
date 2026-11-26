'use strict';

// 入口：初始化数据库、MQTT 客户端和 HTTP 服务。
// broker 连不上不影响 HTTP 启动，mqtt.js 会自己持续重连。

const config = require('./config');
const db = require('./db');
const { createMqtt } = require('./mqtt');
const { createApp } = require('./api');

function logInfo(...args) {
  console.log(new Date().toISOString(), ...args);
}

function logWarn(...args) {
  console.warn(new Date().toISOString(), ...args);
}

db.init(config.dbPath, { staleMs: config.staleMs });
logInfo(`SQLite 已就绪：${config.dbPath}`);

if (config.adminPassword === 'change-me') {
  logWarn('ADMIN_PASSWORD 仍是默认值 change-me，部署前请修改');
}

let mqttBridge = null;
try {
  mqttBridge = createMqtt({ config, db, log: { info: logInfo, warn: logWarn } });
  logInfo(`MQTT 客户端已创建，目标 ${config.mqttUrlForLog}`);
} catch (err) {
  // 配置写错也不让网页挂掉，命令接口会返回 mqtt_offline
  logWarn(`MQTT 客户端初始化失败（HTTP 继续运行）：${err.message}`);
}

const app = createApp({ config, db, mqtt: mqttBridge });
const server = app.listen(config.port, '0.0.0.0', () => {
  logInfo(`HTTP 服务已启动：http://0.0.0.0:${config.port}/`);
});

server.on('error', (err) => {
  logWarn(`HTTP 监听失败：${err.message}`);
  process.exit(1);
});

let closing = false;
function shutdown(signal) {
  if (closing) return;
  closing = true;
  logInfo(`收到 ${signal}，正在退出…`);

  server.close(() => {
    if (mqttBridge) mqttBridge.close();
    db.close();
    process.exit(0);
  });

  // 兜底：连接没关干净也强制退出
  setTimeout(() => process.exit(0), 3000).unref();
}

process.on('SIGINT', () => shutdown('SIGINT'));
process.on('SIGTERM', () => shutdown('SIGTERM'));
process.on('unhandledRejection', (err) => {
  logWarn('未处理的 Promise 异常：', err);
});
