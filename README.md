# Youran (悠然)

[English](README.md) | [简体中文](README_ZH.md)

Youran is a little toy I’m making for my two children, Youyou and Ranran, with an ESP32-S3-Touch-AMOLED-1.75C development board. I hope that as they play, they’ll start to wonder how the board knows where they touched the screen. That’s the kind of curiosity about smart hardware I want to encourage.

## What the kids can do

From the ESP-Brookesia touchscreen home screen, Youyou and Ranran can open a game of tic-tac-toe or try to merge matching tiles in 2048. The project also includes an AI agent named Xiaodou (小豆).

## How to Run

```bash
idf.py set-target esp32s3 build flash monitor
```

## Expected Result

The device opens the desktop. Tap 小豆 to launch the agent. Pair it in the Xiaozhi console using the code shown on the device, then hold the talk button to record and release to send. Initialize the pinned ESP-Claw source with `git submodule update --init third_party/esp-claw` before building. See the [GLM-5.3 Wi-Fi probe](docs/xiaodou-direct.md) for provisioning and on-device testing.

## Troubleshooting

- Keep the 40 KB PSRAM stack of the LVGL task (`LVGL_TASK_STACK_SIZE` in `main/main.cpp`) and the memory options in `sdkconfig.defaults` unless the change is re-tested on hardware with every supported ESP-IDF version.
- Before updating LVGL, display, touch, audio or Brookesia dependencies, check that the project still builds with every supported ESP-IDF version. If a newer Brookesia release changes the supported ESP-IDF range, update the project manifests and this README together.
- A successful build does not cover display, touch, PMU or sensor initialization; check them on the board.
