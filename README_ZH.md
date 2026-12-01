# 03_esp-brookesia

[English](README.md) | [简体中文](README_ZH.md)

## 功能

运行 ESP-Brookesia 手机风格界面及悠然内置应用。

## 硬件需求

- ESP32-S3-Touch-AMOLED-1.75C 开发板

## 怎么运行

```bash
idf.py set-target esp32s3 build flash monitor
```

## 预期现象

开机进入桌面，点击「小豆」图标打开 Agent。首次联网后按屏幕验证码绑定小智设备，之后按住说话，松开发送。构建前运行 `git submodule update --init third_party/esp-claw`。凭证配置和验收步骤见[小豆通过 Wi-Fi 调用 GLM-5.3](docs/xiaodou-direct.md)。

## 常见问题

- LVGL 任务使用 40 KB 的 PSRAM 栈（`main/main.cpp` 的 `LVGL_TASK_STACK_SIZE`）。除非已在全部受支持的 ESP-IDF 版本上重新做过硬件验证，否则不要改动它和 `sdkconfig.defaults` 里的内存相关选项。
- 更新 LVGL、显示、触摸、音频或 Brookesia 依赖前，先确认本示例在全部受支持的 ESP-IDF 版本上仍能构建。如果新的 Brookesia 版本改变了支持的 ESP-IDF 范围，请同步更新示例清单和本文档。
- 构建通过不代表显示、触摸、PMU 和传感器初始化正常，这些仍需在开发板上检查。

## 设备操作

在「设置 → Wi-Fi 扫描」中点选网络并输入密码。旧网络重连期间也可以切换。若要用手机配网，请在设置中打开「连接 Wi-Fi」。

应用内长按 BOOT 约一秒可回到桌面。显示测试和画板也支持短按 BOOT 退出。

在「设置 → Wi-Fi 扫描」或「连接状态」中点「断开 Wi-Fi」可停止当前连接和后台重试。已保存的网络在下次启动时仍可自动连接。

在「设置 → 蓝牙」中点「扫描设备」，选择附近可连接的 BLE 外设；要让手机发起连接，点「允许连接」，然后在手机的 BLE 应用中选择 Youran。可以在设备上点「断开连接」，也可以由对端断开。设备一次维持一条 BLE 连接。
