#pragma once
#include <stdint.h>
#include <stddef.h>

namespace hub {

// 收到命令时回调（在 MQTT 任务上下文里调用，不要在里面做耗时操作）
typedef void (*CmdHandler)(const char* data, int len);

void begin();
void loop();
void setCommandHandler(CmdHandler h);

bool mqttConnected();
const char* ipString();

void publishState();
void publishEvent(const char* json);
void publishAck(const char* json);

} // namespace hub
