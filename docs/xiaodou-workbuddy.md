# 小豆的 ESP-Claw 订阅模型验证

本文记录历史版本 `0ed7a46` 的 USB 订阅测试。当前固件见[Wi-Fi 直连验证](xiaodou-direct.md)。

验证版本使用 ESP-IDF 6.1、ESP32-S3-Touch-AMOLED-1.75C，以及固定在 50072775 的 ESP-Claw。小豆是开机默认应用。板端通过 claw_core_start_run 发起文本请求，调用注册的 workbuddy_usb 后端，最终从 claw_core_receive_for 取得模型回复并校验。USB 连接的电脑负责调用已登录的腾讯 CodeBuddy CLI。模型账号凭证保留在电脑上。

## 复现

1. 在 Youran 根目录运行 `git submodule update --init third_party/esp-claw`，激活 ESP-IDF 环境，运行 `idf.py -p PORT build flash`。
2. 在电脑上安装官方 `@tencent-ai/codebuddy-code` CLI，使用 `/login` 登录持有 WorkBuddy 订阅的同一账号。此次测试使用 CLI 2.188.0。
3. 关闭占用串口的 monitor，在 ESP-IDF 的 Python 环境运行 `python scripts/workbuddy-probe.py PORT --model glm-5.3`。可用 `--cli` 指定 CLI 路径。脚本只发起一轮测试，收到结果后退出。
4. 设备生成一道随机加法题，电脑把请求转给模型，回传带本次编号的回复。板端独立计算预期值，以屏幕校验结果和串口的 `XD_RESULT PASS` 作为往返通过条件。CLI 的 usage_update 事件另行报告实际模型和积分。

## 2026-12-01 真机结果

| 项目 | 观测结果 |
| --- | --- |
| 板端题目 | 742 + 357 |
| 模型和回复 | glm-5.3 返回 1099 |
| 本轮用量 | CodeBuddy 报告 1.13 积分 |
| 设备校验 | XD_RESULT PASS |

这是经电脑 USB 桥接的订阅调用。当前固件仅演示单轮文本，不采集麦克风。账户积分流水中基础积分、赠送积分等细分类别未核对。独立 Wi-Fi 接入、自由对话及语音选型需分别验证。

[ESP-Claw 源码](https://github.com/espressif/esp-claw/tree/50072775cfa20d7ce25a9b27591d9d7c8b9dbab5) · [CodeBuddy 无头模式](https://www.workbuddy.cn/docs/cli/headless) · [WorkBuddy 积分共享说明](https://www.codebuddy.cn/docs/workbuddy/Pricing)
