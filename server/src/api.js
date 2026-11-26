'use strict';

// Express 路由：登录、设备管理、状态查询、命令下发、事件列表。

const path = require('node:path');
const crypto = require('node:crypto');
const express = require('express');
const { buildCommand } = require('./mqtt');

const ID_RE = /^[a-zA-Z0-9_-]{1,32}$/;
const WEB_DIR = path.join(__dirname, '..', 'web');

function createApp({ config, db, mqtt }) {
  const app = express();

  // 登录 token 只放内存，重启即失效
  const tokens = new Map(); // token -> 过期时间戳

  app.disable('x-powered-by');
  app.use(express.json({ limit: '64kb' }));
  app.use('/api', (req, res, next) => {
    res.set('Cache-Control', 'no-store');
    next();
  });

  function sweepTokens() {
    const now = Date.now();
    for (const [token, expiresAt] of tokens) {
      if (expiresAt <= now) tokens.delete(token);
    }
  }

  function issueToken() {
    // SESSION_SECRET 参与签名，token 本身仍是随机的
    const nonce = crypto.randomBytes(24).toString('hex');
    const signature = crypto.createHmac('sha256', config.sessionSecret)
      .update(nonce)
      .digest('hex')
      .slice(0, 32);
    const token = `${nonce}.${signature}`;
    tokens.set(token, Date.now() + config.tokenTtlMs);
    sweepTokens();
    return token;
  }

  function passwordOk(input) {
    if (typeof input !== 'string' || input.length === 0) return false;
    const given = crypto.createHash('sha256').update(input).digest();
    const expected = crypto.createHash('sha256').update(config.adminPassword).digest();
    return crypto.timingSafeEqual(given, expected);
  }

  function requireAuth(req, res, next) {
    const header = req.get('authorization') || '';
    const match = /^Bearer (.+)$/.exec(header);
    const token = match ? match[1].trim() : '';
    const expiresAt = tokens.get(token);

    if (!token || !expiresAt) {
      return res.status(401).json({ ok: false, error: 'unauthorized' });
    }
    if (expiresAt <= Date.now()) {
      tokens.delete(token);
      return res.status(401).json({ ok: false, error: 'token_expired' });
    }
    next();
  }

  // ---- 无需鉴权 ----

  app.get('/api/health', (req, res) => {
    res.json({ ok: true });
  });

  app.post('/api/login', (req, res) => {
    const password = req.body && req.body.password;
    if (!passwordOk(password)) {
      return res.status(401).json({ ok: false, error: 'bad_password' });
    }
    res.json({ token: issueToken() });
  });

  // ---- 以下全部要鉴权 ----

  app.use('/api', requireAuth);

  app.get('/api/devices', (req, res) => {
    res.json({ devices: db.listDevices() });
  });

  app.post('/api/devices', (req, res) => {
    const body = req.body || {};
    const id = typeof body.id === 'string' ? body.id.trim() : '';
    const name = typeof body.name === 'string' ? body.name.trim() : '';

    if (!ID_RE.test(id)) {
      return res.status(400).json({ ok: false, error: 'bad_id' });
    }
    if (name.length < 1 || name.length > 64) {
      return res.status(400).json({ ok: false, error: 'bad_name' });
    }
    if (db.getDevice(id)) {
      return res.status(409).json({ ok: false, error: 'device_exists' });
    }

    const device = db.addDevice(id, name);
    res.status(201).json({ ok: true, device });
  });

  app.delete('/api/devices/:id', (req, res) => {
    const { id } = req.params;
    if (!db.getDevice(id)) {
      return res.status(404).json({ ok: false, error: 'device_not_found' });
    }
    db.deleteDevice(id);
    res.json({ ok: true });
  });

  app.get('/api/devices/:id', (req, res) => {
    const { id } = req.params;
    const device = db.getDevice(id);
    if (!device) {
      return res.status(404).json({ ok: false, error: 'device_not_found' });
    }
    res.json({
      device,
      state: db.getState(id),
      events: db.listEvents(id, 50)
    });
  });

  app.get('/api/devices/:id/events', (req, res) => {
    const { id } = req.params;
    if (!db.getDevice(id)) {
      return res.status(404).json({ ok: false, error: 'device_not_found' });
    }

    let limit = 100;
    if (req.query.limit !== undefined) {
      const parsed = Number(req.query.limit);
      if (!Number.isInteger(parsed) || parsed < 1) {
        return res.status(400).json({ ok: false, error: 'bad_limit' });
      }
      limit = Math.min(parsed, 500);
    }

    res.json({ events: db.listEvents(id, limit) });
  });

  // 清空该设备的全部事件（网页"清空日志"）
  app.delete('/api/devices/:id/events', (req, res) => {
    const { id } = req.params;
    if (!db.getDevice(id)) {
      return res.status(404).json({ ok: false, error: 'device_not_found' });
    }
    const removed = db.clearEvents(id);
    res.json({ ok: true, removed });
  });

  app.post('/api/devices/:id/cmd', (req, res, next) => {    const { id } = req.params;
    if (!db.getDevice(id)) {
      return res.status(404).json({ ok: false, error: 'device_not_found' });
    }
    if (!mqtt) {
      return res.status(503).json({ ok: false, error: 'mqtt_offline' });
    }

    const body = req.body || {};
    const built = buildCommand(body.cmd, body.args);
    if (!built.ok) {
      return res.status(400).json({ ok: false, error: built.error });
    }

    mqtt.sendCommand(id, built.text).then((result) => {
      if (result.ok) {
        return res.json({ ok: true, ack: result.ack });
      }
      // 超时 / 断线 / 发布失败都带上错误码，前端直接显示
      let status = 502;
      if (result.error === 'ack_timeout') status = 504;
      if (result.error === 'mqtt_offline') status = 503;

      const body = { ok: false, error: result.error };
      if (result.ack) body.ack = result.ack;
      res.status(status).json(body);
    }).catch(next);
  });

  // 网页静态文件，纯原生、可离线加载
  app.use(express.static(WEB_DIR, { index: 'index.html', maxAge: 0 }));

  app.use('/api', (req, res) => {
    res.status(404).json({ ok: false, error: 'not_found' });
  });

  // JSON 解析失败等一律回 JSON，方便前端显示错误
  app.use((err, req, res, next) => {
    if (err && err.type === 'entity.parse.failed') {
      return res.status(400).json({ ok: false, error: 'bad_json' });
    }
    console.error('[api] 未处理错误：', err);
    res.status(500).json({ ok: false, error: 'internal_error' });
  });

  return app;
}

module.exports = { createApp };
