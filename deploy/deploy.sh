#!/bin/bash
# 一键部署 / 更新。在仓库根目录执行：
#   bash deploy/deploy.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/server"

# ---- 1. 首次运行自动生成凭据 ----
if [ ! -f .env ]; then
  echo "[deploy] 没有 server/.env，自动生成凭据 ..."
  ADMIN_PASSWORD="$(head -c 16 /dev/urandom | base64 | tr -dc 'a-zA-Z0-9' | head -c 10)"
  SESSION_SECRET="$(head -c 32 /dev/urandom | od -An -tx1 | tr -d ' \n')"
  MQTT_PASSWORD="$(head -c 12 /dev/urandom | od -An -tx1 | tr -d ' \n')"
  {
    echo "ADMIN_PASSWORD=$ADMIN_PASSWORD"
    echo "SESSION_SECRET=$SESSION_SECRET"
    echo "MQTT_PASSWORD=$MQTT_PASSWORD"
  } > .env
  chmod 600 .env
  echo
  echo "  ================= 请记下来 ================="
  echo "  网页登录密码 : $ADMIN_PASSWORD"
  echo "  MQTT 密码    : $MQTT_PASSWORD"
  echo "  这两项要写进 config/site.env（ADMIN_PASSWORD / MQTT_PASS）再烧录"
  echo "  ==========================================="
  echo
fi

set -a
. ./.env
set +a

: "${ADMIN_PASSWORD:?server/.env 缺少 ADMIN_PASSWORD}"
: "${SESSION_SECRET:?server/.env 缺少 SESSION_SECRET}"
: "${MQTT_PASSWORD:?server/.env 缺少 MQTT_PASSWORD}"
export ADMIN_PASSWORD SESSION_SECRET MQTT_PASSWORD

# ---- 1.5 设备侧配置一致性 ----
# 固件只读 config/site.env，其中 MQTT_PASS 必须和这里生成的 broker 密码一致，
# 否则设备会一直连不上 broker，而症状（串口反复重连）看起来像 WiFi 问题。
SITE_ENV="$ROOT/config/site.env"
if [ -f "$SITE_ENV" ]; then
  SITE_MQTT_PASS="$(sed -n 's/^MQTT_PASS="\{0,1\}\([^"]*\)"\{0,1\}[[:space:]]*$/\1/p' "$SITE_ENV" | head -1)"
  if [ -n "$SITE_MQTT_PASS" ] && [ "$SITE_MQTT_PASS" != "$MQTT_PASSWORD" ]; then
    echo "[deploy] 警告：config/site.env 的 MQTT_PASS 与 server/.env 的 MQTT_PASSWORD 不一致" >&2
    echo "[deploy]       设备会连不上 broker，请把两边改成同一个值" >&2
  fi
fi

mkdir -p data

# ---- 2. broker 密码文件 ----
echo "[deploy] 生成 mosquitto 密码文件 ..."
docker run --rm --user root -v "$PWD/mosquitto:/m" eclipse-mosquitto:2 \
  sh -c "mosquitto_passwd -b -c /m/passwd shutter '$MQTT_PASSWORD' && chmod 644 /m/passwd"

# ---- 3. 构建并启动 ----
echo "[deploy] 构建镜像并启动 ..."
docker compose -p shutter-rf up -d --build

# ---- 4. 等就绪 ----
echo "[deploy] 等待服务就绪 ..."
ok=0
for _ in $(seq 1 40); do
  if curl -fsS http://127.0.0.1:18090/api/health >/dev/null 2>&1; then ok=1; break; fi
  sleep 2
done
if [ "$ok" != "1" ]; then
  echo "[deploy] 启动失败，下面是 api 日志：" >&2
  docker compose -p shutter-rf logs --tail 80 api >&2 || true
  exit 1
fi

IP="$(hostname -I | awk '{print $1}')"
echo
echo "[deploy] 完成"
echo "  网页   http://$IP:18090"
echo "  MQTT   $IP:1883  (用户 shutter / 密码 $MQTT_PASSWORD)"
