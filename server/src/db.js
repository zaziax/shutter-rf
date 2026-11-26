'use strict';

// better-sqlite3 建表、演示数据与所有查询。

const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const Database = require('better-sqlite3');

let db = null;
// 心跳兜底：设备断电不会发 FIN，broker 要等 keepalive 超时才发遗嘱（本固件 30s，约 45s）。
// 如果 broker 重启（mosquitto persistence=false 会丢遗嘱）或者遗嘱丢了，online 会永远为 1。
// 所以超过这个时长没收到 state，一律按离线算。
let staleMs = 90000;

function isFresh(updatedAt) {
  return typeof updatedAt === 'number' && updatedAt > 0 && (Date.now() - updatedAt) < staleMs;
}

function init(dbPath, options) {
  if (options && Number.isInteger(options.staleMs) && options.staleMs > 0) {
    staleMs = options.staleMs;
  }
  fs.mkdirSync(path.dirname(dbPath), { recursive: true });

  db = new Database(dbPath);
  db.pragma('journal_mode = WAL');
  db.pragma('foreign_keys = ON');

  db.exec(`
    CREATE TABLE IF NOT EXISTS devices (
      id TEXT PRIMARY KEY,
      secret TEXT,
      name TEXT,
      created_at INTEGER
    );

    CREATE TABLE IF NOT EXISTS device_state (
      device_id TEXT PRIMARY KEY,
      online INTEGER,
      payload TEXT,
      updated_at INTEGER
    );

    CREATE TABLE IF NOT EXISTS events (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      device_id TEXT,
      ts INTEGER,
      type TEXT,
      payload TEXT
    );

    CREATE INDEX IF NOT EXISTS idx_events_device ON events (device_id, id DESC);
  `);

  // 首次启动塞一台演示设备，方便网页直接打开
  const count = db.prepare('SELECT COUNT(*) AS n FROM devices').get().n;
  if (count === 0) {
    db.prepare('INSERT INTO devices (id, secret, name, created_at) VALUES (?, ?, ?, ?)').run(
      'shutter-01',
      crypto.randomBytes(16).toString('hex'),
      '卷帘门1',
      Date.now()
    );
    console.log('[db] 已插入演示设备 shutter-01（卷帘门1）');
  }

  return db;
}

// 当前连接；未初始化时直接报错，避免静默失败
function conn() {
  if (!db) throw new Error('数据库尚未初始化');
  return db;
}

function listDevices() {
  const rows = conn().prepare(`
    SELECT d.id, d.name, COALESCE(s.online, 0) AS online, s.updated_at
    FROM devices d
    LEFT JOIN device_state s ON s.device_id = d.id
    ORDER BY d.created_at ASC, d.id ASC
  `).all();

  // 心跳过期的设备纠正成离线，避免网页一直挂着"在线"
  return rows.map((row) => ({
    ...row,
    online: row.online === 1 && isFresh(row.updated_at) ? 1 : 0
  }));
}

// 不返回 secret，secret 只留在服务端
function getDevice(id) {
  return conn().prepare('SELECT id, name, created_at FROM devices WHERE id = ?').get(id) || null;
}

function addDevice(id, name) {
  conn().prepare('INSERT INTO devices (id, secret, name, created_at) VALUES (?, ?, ?, ?)').run(
    id,
    crypto.randomBytes(16).toString('hex'),
    name,
    Date.now()
  );
  return getDevice(id);
}

// 删除设备及其状态、事件，放在一个事务里
function deleteDevice(id) {
  const run = conn().transaction((deviceId) => {
    conn().prepare('DELETE FROM events WHERE device_id = ?').run(deviceId);
    conn().prepare('DELETE FROM device_state WHERE device_id = ?').run(deviceId);
    return conn().prepare('DELETE FROM devices WHERE id = ?').run(deviceId).changes;
  });
  return run(id) > 0;
}

function getState(deviceId) {
  const row = conn().prepare(
    'SELECT online, payload, updated_at FROM device_state WHERE device_id = ?'
  ).get(deviceId);
  if (!row) return null;

  let payload = null;
  try {
    payload = JSON.parse(row.payload);
  } catch (err) {
    payload = null;
  }
  return {
    online: row.online === 1 && isFresh(row.updated_at),
    updated_at: row.updated_at,
    payload
  };
}

// state 报文整体存进 payload，online 单独列出来方便列表查询
function saveState(deviceId, payload) {
  const online = payload && payload.online === false ? 0 : 1;

  // 遗嘱报文只有 {"online":false}。如果拿它整体覆盖，网页上离线设备的
  // 槽位会全变成"未学习"，看起来像坏了。所以缺少 slots 时与旧报文合并。
  let stored = payload;
  if (payload && payload.slots === undefined) {
    const prev = getState(deviceId);
    if (prev && prev.payload && typeof prev.payload === 'object') {
      stored = Object.assign({}, prev.payload, payload);
    }
  }

  conn().prepare(`
    INSERT INTO device_state (device_id, online, payload, updated_at)
    VALUES (?, ?, ?, ?)
    ON CONFLICT(device_id) DO UPDATE SET
      online = excluded.online,
      payload = excluded.payload,
      updated_at = excluded.updated_at
  `).run(deviceId, online, JSON.stringify(stored), Date.now());
}

// 服务端与 broker 断开时，所有设备都算离线；不动 updated_at，保留最后心跳时间
function markAllOffline() {
  conn().prepare('UPDATE device_state SET online = 0 WHERE online <> 0').run();
}

function addEvent(deviceId, type, payload) {
  conn().prepare(
    'INSERT INTO events (device_id, ts, type, payload) VALUES (?, ?, ?, ?)'
  ).run(deviceId, Date.now(), type, JSON.stringify(payload));
}

// 最新的在前
function listEvents(deviceId, limit = 50) {
  const rows = conn().prepare(
    'SELECT id, ts, type, payload FROM events WHERE device_id = ? ORDER BY id DESC LIMIT ?'
  ).all(deviceId, limit);

  return rows.map((row) => {
    let payload = null;
    try {
      payload = JSON.parse(row.payload);
    } catch (err) {
      payload = null;
    }
    return { id: row.id, ts: row.ts, type: row.type, payload };
  });
}

// 清空某设备的全部事件（网页"清空日志"）
function clearEvents(deviceId) {
  return conn().prepare('DELETE FROM events WHERE device_id = ?').run(deviceId).changes;
}

function close() {
  if (db) {
    db.close();
    db = null;
  }
}

module.exports = {
  init,
  listDevices,
  getDevice,
  addDevice,
  deleteDevice,
  getState,
  saveState,
  markAllOffline,
  addEvent,
  listEvents,
  clearEvents,
  close
};
