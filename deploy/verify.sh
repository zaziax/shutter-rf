#!/bin/bash
# 部署后验收。在仓库根目录执行：
#   bash deploy/verify.sh
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/server"

if [ -f .env ]; then
  set -a; . ./.env; set +a
fi
MQTT_PASSWORD="${MQTT_PASSWORD:-}"
ADMIN_PASSWORD="${ADMIN_PASSWORD:-}"

BASE=http://127.0.0.1:18090

echo "===== 1. 静态资源 ====="
curl -s -o /dev/null -w "health   %{http_code}\n" $BASE/api/health
curl -s -o /dev/null -w "index    %{http_code}\n" $BASE/
curl -s -o /dev/null -w "app.js   %{http_code}\n" $BASE/app.js
curl -s -o /dev/null -w "style    %{http_code}\n" $BASE/style.css
curl -s $BASE/ | grep -o "<title>[^<]*</title>" || true

echo "===== 2. 鉴权 ====="
curl -s -o /dev/null -w "未带 token %{http_code} (应为 401)\n" $BASE/api/devices

echo "===== 3. 登录 ====="
TOKEN=$(curl -s -X POST $BASE/api/login -H 'Content-Type: application/json' \
  -d "{\"password\":\"$ADMIN_PASSWORD\"}" | sed -n 's/.*"token":"\([^"]*\)".*/\1/p')
if [ -z "$TOKEN" ]; then
  echo "登录失败，检查 server/.env 里的 ADMIN_PASSWORD"
  exit 1
fi
echo "token 长度 ${#TOKEN}"
curl -s $BASE/api/devices -H "Authorization: Bearer $TOKEN"; echo

echo "===== 4. MQTT 认证 ====="
if docker exec shutter-rf-mqtt mosquitto_pub -h 127.0.0.1 -t test -m x >/dev/null 2>&1; then
  echo "匿名连接  允许  <-- 不符合预期"
else
  echo "匿名连接  拒绝  OK"
fi
if docker exec shutter-rf-mqtt mosquitto_pub -h 127.0.0.1 -u shutter -P "$MQTT_PASSWORD" -t test -m x >/dev/null 2>&1; then
  echo "密码连接  允许  OK"
else
  echo "密码连接  拒绝  <-- 不符合预期"
fi

echo "===== 5. 服务端与 broker ====="
docker logs shutter-rf-api 2>&1 | grep -a "MQTT 已连接" | tail -1

echo "===== 6. 容器 ====="
docker ps --filter name=shutter-rf --format '{{.Names}}  {{.Status}}  {{.Ports}}'
