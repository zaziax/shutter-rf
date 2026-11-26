"""从 config/site.env 生成 firmware/include/site_config.h。

为什么这么做：WiFi、服务器地址、MQTT 口令这些"每台设备/每个现场都不一样"的值
原来散在 include/secrets.h 里，换环境要改代码。现在只有 config/site.env 一份真源，
编译前自动生成头文件，代码里不出现任何现场数据。

约定：
  - 字符串值建议用双引号包起来（值里含空格、# 时更安全），生成时会去掉引号；
  - MQTT_HOST 留空则沿用 SERVER_HOST；
  - 生成的头文件不参与版本管理（.gitignore 已排除）。
"""

import os
import sys

Import("env")  # noqa: F821  (PlatformIO 注入)

PROJECT_DIR = env.subst("$PROJECT_DIR")            # noqa: F821
REPO_ROOT = os.path.dirname(PROJECT_DIR)           # firmware 的上一级

REQUIRED = ["WIFI_SSID", "WIFI_PASS", "SERVER_HOST", "WEB_PORT",
            "MQTT_PORT", "MQTT_USER", "MQTT_PASS", "DEVICE_ID"]
SECRET_KEYS = {"WIFI_PASS", "MQTT_PASS"}

OUT_PATH = os.path.join(PROJECT_DIR, "include", "site_config.h")


def find_site_env():
    override = os.environ.get("SITE_ENV")
    candidates = [override] if override else []
    candidates += [
        os.path.join(REPO_ROOT, "config", "site.env"),
        os.path.join(PROJECT_DIR, "config", "site.env"),
        os.path.join(PROJECT_DIR, "site.env"),
    ]
    for p in candidates:
        if p and os.path.isfile(p):
            return p
    return None


def parse(path):
    values = {}
    with open(path, "r", encoding="utf-8-sig") as fh:
        for raw in fh:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("export "):
                line = line[len("export "):]
            if "=" not in line:
                continue
            key, val = line.split("=", 1)
            key = key.strip()
            val = val.strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in "\"'":
                val = val[1:-1]
            values[key] = val
    return values


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    path = find_site_env()
    if path is None:
        sys.stderr.write(
            "\n[config] 找不到站点配置文件。\n"
            "         请把 config/site.env.example 复制成 config/site.env 并填好，\n"
            "         或设置环境变量 SITE_ENV 指向文件。\n\n")
        raise SystemExit(1)

    v = parse(path)
    missing = [k for k in REQUIRED if not v.get(k)]
    if missing:
        sys.stderr.write("[config] %s is missing required keys: %s\n" % (path, ", ".join(missing)))
        raise SystemExit(1)

    if not v.get("MQTT_HOST"):
        v["MQTT_HOST"] = v["SERVER_HOST"]

    web_url = "http://%s:%s" % (v["SERVER_HOST"], v["WEB_PORT"])

    lines = [
        "// 自动生成，请勿手改。",
        "// 真源: %s" % os.path.relpath(path, PROJECT_DIR).replace("\\", "/"),
        "// 修改后重新编译即可生效。",
        "#pragma once",
        "",
        '#define SITE_CONFIGURED 1',
        "",
        "// ---- WiFi ----",
        "#define WIFI_SSID %s" % c_str(v["WIFI_SSID"]),
        "#define WIFI_PASS %s" % c_str(v["WIFI_PASS"]),
        "",
        "// ---- 服务器 / 网页 ----",
        "#define SERVER_HOST %s" % c_str(v["SERVER_HOST"]),
        "#define WEB_PORT %s" % v["WEB_PORT"],
        "#define WEB_URL %s" % c_str(web_url),
        "",
        "// ---- MQTT ----",
        "#define MQTT_HOST %s" % c_str(v["MQTT_HOST"]),
        "#define MQTT_PORT %s" % v["MQTT_PORT"],
        "#define MQTT_USER %s" % c_str(v["MQTT_USER"]),
        "#define MQTT_PASS %s" % c_str(v["MQTT_PASS"]),
        "",
        "// ---- 设备身份 ----",
        "#define DEVICE_ID %s" % c_str(v["DEVICE_ID"]),
        "",
    ]
    content = "\n".join(lines)

    old = None
    if os.path.isfile(OUT_PATH):
        with open(OUT_PATH, "r", encoding="utf-8") as fh:
            old = fh.read()
    if old != content:
        os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
        with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(content)

    # 终端打印摘要（密码打码），方便确认这次编译用的是哪套配置
    print("[config] source = %s" % os.path.relpath(path, PROJECT_DIR).replace("\\", "/"))
    for key in ("WIFI_SSID", "SERVER_HOST", "WEB_PORT", "MQTT_HOST",
                "MQTT_PORT", "MQTT_USER", "DEVICE_ID"):
        print("[config]   %-11s = %s" % (key, v.get(key, "")))
    for key in sorted(SECRET_KEYS):
        print("[config]   %-11s = ****** (len=%d)" % (key, len(v.get(key, ""))))
    print("[config]   %-11s = %s" % ("WEB_URL", web_url))

    # 还是模板值就大声提醒：否则会出现"编译成功但设备连不上 WiFi"这种最难查的情况
    placeholders = [k for k in ("WIFI_SSID", "WIFI_PASS", "MQTT_PASS")
                    if v.get(k, "").startswith("YOUR_")]
    if placeholders:
        print("[config] " + "!" * 62)
        print("[config] WARNING: still placeholders, device will stay offline: %s"
              % ", ".join(placeholders))
        print("[config]          edit %s" % path)
        print("[config] " + "!" * 62)


main()

