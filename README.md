# 03_esp-brookesia

[English](README.md) | [简体中文](README_ZH.md)

## What It Does

Runs the ESP-Brookesia phone-style UI with the Youran applications.

## Hardware Required

- ESP32-S3-Touch-AMOLED-1.75C development board

## How to Run

```bash
idf.py set-target esp32s3 build flash monitor
```

## Expected Result

The device opens the desktop. Tap 小豆 to launch the agent. Pair it in the Xiaozhi console using the code shown on the device, then hold the talk button to record and release to send. Initialize the pinned ESP-Claw source with `git submodule update --init third_party/esp-claw` before building. See the [GLM-5.3 Wi-Fi probe](docs/xiaodou-direct.md) for provisioning and on-device testing.

## Troubleshooting

- Keep the 40 KB PSRAM stack of the LVGL task (`LVGL_TASK_STACK_SIZE` in `main/main.cpp`) and the memory options in `sdkconfig.defaults` unless the change is re-tested on hardware with every supported ESP-IDF version.
- Before updating LVGL, display, touch, audio or Brookesia dependencies, check that this example still builds with every supported ESP-IDF version. If a newer Brookesia release changes the supported ESP-IDF range, update the example manifests and this README together.
- A successful build does not cover display, touch, PMU or sensor initialization; check them on the board.
