'use strict';

// MQTT 桥接：订阅 state/event/ack，下发命令，并把 ack 关联回等待中的请求。

const crypto = require('node:crypto');
const mqtt = require('mqtt');

const SLOTS = ['open', 'stop', 'close'];
const TOPICS = ['shutter/v1/+/state', 'shutter/v1/+/event', 'shutter/v1/+/ack'];

// ---------------------------------------------------------------------------
// 命令拼接（PROTOCOL.md 第 4 节）：<cmd>[,<arg1>[,<arg2>]]
// ---------------------------------------------------------------------------

function asInt(value) {
  if (typeof value === 'number') return Number.isInteger(value) ? value : NaN;
  if (typeof value === 'string' && /^\d+$/.test(value.trim())) return Number(value.trim());
  return NaN;
}

function asNumber(value) {
  if (typeof value === 'number') return Number.isFinite(value) ? value : NaN;
  if (typeof value === 'string' && value.trim() !== '') {
    const n = Number(value.trim());
    return Number.isFinite(n) ? n : NaN;
  }
  return NaN;
}

// args 支持 {slot,repeats,timeout,freq} 对象，也支持按位置传的数组
function pick(args, key, index) {
  if (Array.isArray(args)) return args[index];
  if (args && typeof args === 'object') return args[key];
  return undefined;
}

function hasArgs(args) {
  if (args === undefined || args === null) return false;
  if (Array.isArray(args)) return args.length > 0;
  if (typeof args === 'object') return Object.keys(args).length > 0;
  return true;
}

function buildCommand(cmd, args) {
  if (typeof cmd !== 'string') return { ok: false, error: 'bad_cmd' };

  switch (cmd) {
    case 'press': {
      const slot = pick(args, 'slot', 0);
      if (!SLOTS.includes(slot)) return { ok: false, error: 'bad_slot' };

      const rawRepeats = pick(args, 'repeats', 1);
      // repeats 省略时用设备自己的配置
      if (rawRepeats === undefined || rawRepeats === null || rawRepeats === '') {
        return { ok: true, text: `press,${slot}` };
      }
      const repeats = asInt(rawRepeats);
      if (!Number.isInteger(repeats) || repeats < 1 || repeats > 20) {
        return { ok: false, error: 'bad_repeats' };
      }
      return { ok: true, text: `press,${slot},${repeats}` };
    }

    case 'learn': {
      const slot = pick(args, 'slot', 0);
      if (!SLOTS.includes(slot)) return { ok: false, error: 'bad_slot' };

      const rawTimeout = pick(args, 'timeout', 1);
      const timeout = rawTimeout === undefined || rawTimeout === null || rawTimeout === ''
        ? 60000
        : asInt(rawTimeout);
      if (!Number.isInteger(timeout) || timeout < 5000 || timeout > 120000) {
        return { ok: false, error: 'bad_timeout' };
      }
      return { ok: true, text: `learn,${slot},${timeout}` };
    }

    case 'config': {
      const freq = asNumber(pick(args, 'freq', 0));
      if (!Number.isFinite(freq) || freq < 300 || freq > 928) {
        return { ok: false, error: 'bad_freq' };
      }

      const rawRepeats = pick(args, 'repeats', 1);
      if (rawRepeats === undefined || rawRepeats === null || rawRepeats === '') {
        return { ok: true, text: `config,${freq}` };
      }
      const repeats = asInt(rawRepeats);
      if (!Number.isInteger(repeats) || repeats < 1 || repeats > 20) {
        return { ok: false, error: 'bad_repeats' };
      }
      return { ok: true, text: `config,${freq},${repeats}` };
    }

    case 'cancel':
    case 'reboot': {
      // 这两个命令不带参数
      if (hasArgs(args)) return { ok: false, error: 'unexpected_args' };
      return { ok: true, text: cmd };
    }

    default:
      return { ok: false, error: 'unknown_cmd' };
  }
}

// ---------------------------------------------------------------------------
// 每设备一条串行队列 + ack 关联
//
// ack 里没有命令 id，所以同一设备同一时刻只允许一条命令在飞：
// 收到该设备的 ack 就认为是在飞的那一条，直接 resolve。
// ---------------------------------------------------------------------------

function createCommandDispatcher({ ackTimeoutMs, publish, log, available }) {
  const chains = new Map(); // deviceId -> 队尾 Promise（只用于排队，不关心结果）
  const pending = new Map(); // deviceId -> 当前在飞的命令

  function run(deviceId, text) {
    // 排队期间可能已经断线，轮到自己时再确认一次
    if (available && !available()) {
      return Promise.resolve({ ok: false, error: 'mqtt_offline' });
    }

    return new Promise((resolve) => {
      const timer = setTimeout(() => {
        pending.delete(deviceId);
        if (log) log(`命令 ack 超时：${deviceId} ${text}`);
        resolve({ ok: false, error: 'ack_timeout' });
      }, ackTimeoutMs);

      pending.set(deviceId, { resolve, timer, text });

      publish(deviceId, text, (err) => {
        if (!err) return;
        const current = pending.get(deviceId);
        // 已经超时或已被 ack 处理过就不再重复 resolve
        if (!current || current.timer !== timer) return;
        clearTimeout(timer);
        pending.delete(deviceId);
        if (log) log(`命令发布失败：${deviceId} ${text} (${err.message})`);
        resolve({ ok: false, error: 'publish_failed' });
      });
    });
  }

  // 返回 Promise<{ok, ack?, error?}>，同一设备的命令自动排队
  function send(deviceId, text) {
    const previous = chains.get(deviceId) || Promise.resolve();
    const job = previous.then(
      () => run(deviceId, text),
      () => run(deviceId, text)
    );
    // 队尾吞掉异常，避免一条失败卡死整个队列
    chains.set(deviceId, job.then(() => {}, () => {}));
    return job;
  }

  function handleAck(deviceId, ack) {
    const current = pending.get(deviceId);
    if (!current) return false;

    clearTimeout(current.timer);
    pending.delete(deviceId);

    const failed = ack && ack.ok === false;
    current.resolve({
      ok: !failed,
      ack: ack || {},
      error: failed ? (typeof ack.detail === 'string' ? ack.detail : 'device_error') : undefined
    });
    return true;
  }

  // 断线时把所有在飞命令立刻失败掉，不让 HTTP 请求干等
  function failAll(reason) {
    for (const [deviceId, current] of pending) {
      clearTimeout(current.timer);
      current.resolve({ ok: false, error: reason });
      pending.delete(deviceId);
    }
  }

  return { send, handleAck, failAll };
}

// ---------------------------------------------------------------------------
// MQTT 客户端
// ---------------------------------------------------------------------------

function createMqtt({ config, db, log }) {
  const logInfo = (log && log.info) || console.log;
  const logWarn = (log && log.warn) || console.warn;

  const client = mqtt.connect(config.mqttUrl, {
    clientId: `shutter-server-${crypto.randomBytes(4).toString('hex')}`,
    protocolVersion: 4, // MQTT 3.1.1
    clean: true,
    keepalive: 30,
    reconnectPeriod: 2000,
    connectTimeout: 5000,
    resubscribe: true
  });

  const dispatcher = createCommandDispatcher({
    ackTimeoutMs: config.ackTimeoutMs,
    log: logWarn,
    available: () => client.connected,
    publish(deviceId, text, cb) {
      client.publish(`shutter/v1/${deviceId}/cmd`, text, { qos: 1, retain: false }, cb);
    }
  });

  const lastOnline = new Map();

  function handleState(deviceId, payload) {
    db.saveState(deviceId, payload);
    const online = payload.online === false ? 0 : 1;
    if (lastOnline.get(deviceId) !== online) {
      lastOnline.set(deviceId, online);
      logInfo(`设备 ${deviceId} ${online ? '上线' : '离线'}`);
    }
  }

  function handleMessage(topic, buffer) {
    const match = /^shutter\/v1\/([^/]+)\/(state|event|ack)$/.exec(topic);
    if (!match) return;

    const deviceId = match[1];
    const kind = match[2];

    let payload;
    try {
      payload = JSON.parse(buffer.toString('utf8'));
    } catch (err) {
      logWarn(`收到设备 ${deviceId} 无法解析的 ${kind}，已丢弃`);
      return;
    }
    if (!payload || typeof payload !== 'object') {
      logWarn(`收到设备 ${deviceId} 空的 ${kind}，已丢弃`);
      return;
    }

    // 数据库里没有的设备一律丢弃
    if (!db.getDevice(deviceId)) {
      logWarn(`收到未知设备 ${deviceId} 的 ${kind}，已丢弃`);
      return;
    }

    if (kind === 'state') {
      handleState(deviceId, payload);
      return;
    }

    if (kind === 'event') {
      const type = typeof payload.type === 'string' ? payload.type : 'unknown';
      db.addEvent(deviceId, type, payload);
      logInfo(`设备 ${deviceId} 事件：${type}`);
      return;
    }

    // ack
    if (!dispatcher.handleAck(deviceId, payload)) {
      logWarn(`收到设备 ${deviceId} 的 ack，但当前没有在飞的命令，已忽略`);
    }
  }

  client.on('connect', () => {
    logInfo(`MQTT 已连接：${config.mqttUrlForLog}`);
    client.subscribe(TOPICS, { qos: 1 }, (err) => {
      if (err) logWarn(`MQTT 订阅失败：${err.message}`);
      else logInfo('MQTT 已订阅 state / event / ack');
    });
  });

  client.on('reconnect', () => logInfo('MQTT 正在重连…'));

  // 断线：全部标记离线，在飞的命令立刻失败
  client.on('close', () => {
    logWarn('MQTT 连接断开，所有设备标记为离线');
    try {
      db.markAllOffline();
    } catch (err) {
      logWarn(`标记设备离线失败：${err.message}`);
    }
    dispatcher.failAll('mqtt_offline');
  });

  // broker 连不上时 mqtt.js 会持续重连，这里只记日志，绝不抛出
  client.on('error', (err) => {
    logWarn(`MQTT 连接错误：${err.message}（将继续重连）`);
  });

  client.on('message', handleMessage);

  async function sendCommand(deviceId, text) {
    if (!client.connected) return { ok: false, error: 'mqtt_offline' };
    return dispatcher.send(deviceId, text);
  }

  function close() {
    dispatcher.failAll('mqtt_offline');
    client.end(true);
  }

  return {
    client,
    sendCommand,
    isConnected: () => client.connected,
    close
  };
}

module.exports = {
  SLOTS,
  buildCommand,
  createCommandDispatcher,
  createMqtt
};
