# 悠然

[English](README.md) | [简体中文](README_ZH.md)

悠然是我用 ESP32-S3-Touch-AMOLED-1.75C 开发板给两个孩子悠悠和然然做的小玩具。我希望她们玩着玩着，会好奇手指点在屏幕上，小板子怎么就知道了。做这个玩具，就是想让她们从这些小问题开始，对智能硬件产生兴趣。

## 可以怎么玩

在 ESP-Brookesia 触屏桌面上点开游戏，悠悠和然然可以玩一局井字棋，也可以在 2048 里试着把相同的数字合在一起。项目里还有一个叫「小豆」的 AI 助手（Agent）。

## 怎么运行

```bash
idf.py set-target esp32s3 build flash monitor
```

## 预期现象

开机进入桌面，点击「小豆」图标打开 Agent。首次联网后按屏幕验证码绑定小智设备，之后按住说话，松开发送。构建前运行 `git submodule update --init third_party/esp-claw`。凭证配置和验收步骤见[小豆通过 Wi-Fi 调用 GLM-5.3](docs/xiaodou-direct.md)。

## 常见问题

- LVGL 任务使用 40 KB 的 PSRAM 栈（`main/main.cpp` 的 `LVGL_TASK_STACK_SIZE`）。除非已在全部受支持的 ESP-IDF 版本上重新做过硬件验证，否则不要改动它和 `sdkconfig.defaults` 里的内存相关选项。
- 更新 LVGL、显示、触摸、音频或 Brookesia 依赖前，先确认本项目在全部受支持的 ESP-IDF 版本上仍能构建。如果新的 Brookesia 版本改变了支持的 ESP-IDF 范围，请同步更新项目清单和本文档。
- 构建通过不代表显示、触摸、PMU 和传感器初始化正常，这些仍需在开发板上检查。

## 设备操作

在「设置 → Wi-Fi 扫描」中点选网络并输入密码。旧网络重连期间也可以切换。若要用手机配网，请在设置中打开「连接 Wi-Fi」。

应用内长按 BOOT 约一秒可回到桌面。显示测试和画板也支持短按 BOOT 退出。

在「设置 → Wi-Fi 扫描」或「连接状态」中点「断开 Wi-Fi」可停止当前连接和后台重试。已保存的网络在下次启动时仍可自动连接。

在「设置 → 蓝牙」中点「扫描设备」，选择附近可连接的 BLE 外设；要让手机发起连接，点「允许连接」，然后在手机的 BLE 应用中选择 Youran。可以在设备上点「断开连接」，也可以由对端断开。设备一次维持一条 BLE 连接。
