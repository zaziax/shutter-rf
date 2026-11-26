#include "hub.h"
#include "config.h"
#include "site_config.h"
#include "store.h"
#include "cc1101.h"
#include "rf.h"

#include <WiFi.h>
#include <string.h>
#include <mqtt_client.h>

namespace {

esp_mqtt_client_handle_t s_client = nullptr;
volatile bool s_connected = false;
bool s_started      = false;
bool s_pendingState = false;

char s_topicState[80];
char s_topicEvent[80];
char s_topicAck[80];
char s_topicCmd[80];
char s_uri[112];

hub::CmdHandler s_handler = nullptr;

// ---------------------------------------------------------------------------

void mqttEventCb(void* arg, esp_event_base_t base, int32_t id, void* data) {
    auto* e = static_cast<esp_mqtt_event_handle_t>(data);
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_connected    = true;
        s_pendingState = true;
        LOG("[mqtt] 已连接\n");
        esp_mqtt_client_subscribe(s_client, s_topicCmd, 1);
        break;

    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        LOG("[mqtt] 断开，等待自动重连\n");
        break;

    case MQTT_EVENT_DATA:
        // 命令都很短，正常一次收全；分片就丢弃让服务端重发
        if (s_handler && e->data_len > 0 && e->total_data_len == e->data_len) {
            s_handler(e->data, e->data_len);
        }
        break;

    default:
        break;
    }
}

void startMqtt() {
    snprintf(s_uri, sizeof(s_uri), "mqtt://%s:%d", MQTT_HOST, MQTT_PORT);

    esp_mqtt_client_config_t cfg = {};
    cfg.uri       = s_uri;
    cfg.client_id = DEVICE_ID;
    // 断电容忍度：broker 在 1.5 倍 keepalive 后才判定掉线并发布遗嘱。
    // 30s 意味着网页最长要 45s 才变成离线，15s 缩短到约 22s。
    cfg.keepalive = 15;
    cfg.disable_auto_reconnect = false;

    if (strlen(MQTT_USER) > 0) {
        cfg.username = MQTT_USER;
        cfg.password = MQTT_PASS;
    }

    cfg.lwt_topic   = s_topicState;
    cfg.lwt_msg     = "{\"online\":false}";
    cfg.lwt_msg_len = 0;
    cfg.lwt_qos     = 1;
    cfg.lwt_retain  = 1;

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == nullptr) {
        LOG("[mqtt] 初始化失败\n");
        return;
    }
    esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY, mqttEventCb, nullptr);
    if (esp_mqtt_client_start(s_client) != ESP_OK) {
        LOG("[mqtt] 启动失败\n");
        s_client = nullptr;
        return;
    }
    s_started = true;
    LOG("[mqtt] 连接 %s\n", s_uri);
}

} // namespace

// ---------------------------------------------------------------------------

void hub::begin() {
    snprintf(s_topicState, sizeof(s_topicState), "shutter/v1/%s/state", DEVICE_ID);
    snprintf(s_topicEvent, sizeof(s_topicEvent), "shutter/v1/%s/event", DEVICE_ID);
    snprintf(s_topicAck,   sizeof(s_topicAck),   "shutter/v1/%s/ack",   DEVICE_ID);
    snprintf(s_topicCmd,   sizeof(s_topicCmd),   "shutter/v1/%s/cmd",   DEVICE_ID);

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    LOG("[wifi] 连接 SSID=%s ...\n", WIFI_SSID);
}

void hub::setCommandHandler(CmdHandler h) {
    s_handler = h;
}

bool hub::mqttConnected() { return s_connected; }

const char* hub::ipString() {
    static char ip[20] = "0.0.0.0";
    if (WiFi.status() == WL_CONNECTED) {
        IPAddress a = WiFi.localIP();
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    }
    return ip;
}

void hub::loop() {
    static uint32_t lastWifiTry = 0;

    if (WiFi.status() != WL_CONNECTED) {
        if (millis() - lastWifiTry > 10000) {
            lastWifiTry = millis();
            LOG("[wifi] 未连接，重试\n");
            WiFi.disconnect();
            WiFi.begin(WIFI_SSID, WIFI_PASS);
        }
        return;
    }

    if (!s_started) startMqtt();

    if (s_pendingState && s_connected) {
        s_pendingState = false;
        publishState();
    }
}

// ---------------------------------------------------------------------------
//  发布
// ---------------------------------------------------------------------------

void hub::publishState() {
    if (!s_connected || s_client == nullptr) return;

    static char buf[1100];
    int n = snprintf(buf, sizeof(buf),
        "{\"online\":true,\"ts\":%lu,\"fw\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
        "\"uptime\":%lu,\"freq\":%.2f,\"radio\":\"%s\",\"ver\":%u,\"tx\":\"%s\",\"slots\":[",
        (unsigned long)(millis() / 1000UL), FW_VERSION, ipString(), (int)WiFi.RSSI(),
        (unsigned long)(millis() / 1000UL), (double)store::freq(),
        radio.ok() ? "ok" : "fail", (unsigned)radio.version(), rf::txModeName());

    for (int i = 0; i < SLOT_COUNT; i++) {
        if (n < 0 || n >= (int)sizeof(buf) - 8) break;
        const SlotCfg& s = store::slot(i);
        if (s.learned) {
            n += snprintf(buf + n, sizeof(buf) - n,
                "%s{\"id\":\"%s\",\"learned\":true,\"code\":\"%06X\",\"t\":%u}",
                i ? "," : "", store::slotId(i),
                (unsigned)s.code, (unsigned)s.tUs);
        } else {
            n += snprintf(buf + n, sizeof(buf) - n,
                "%s{\"id\":\"%s\",\"learned\":false}",
                i ? "," : "", store::slotId(i));
        }
    }
    if (n > 0 && n < (int)sizeof(buf) - 4) {
        snprintf(buf + n, sizeof(buf) - n, "]}");
    } else {
        buf[sizeof(buf) - 3] = ']';
        buf[sizeof(buf) - 2] = '}';
        buf[sizeof(buf) - 1] = '\0';
    }

    esp_mqtt_client_publish(s_client, s_topicState, buf, 0, 1, 1);
}

void hub::publishEvent(const char* json) {
    if (!s_connected || s_client == nullptr || json == nullptr) return;
    esp_mqtt_client_publish(s_client, s_topicEvent, json, 0, 1, 0);
}

void hub::publishAck(const char* json) {
    if (!s_connected || s_client == nullptr || json == nullptr) return;
    esp_mqtt_client_publish(s_client, s_topicAck, json, 0, 1, 0);
}
