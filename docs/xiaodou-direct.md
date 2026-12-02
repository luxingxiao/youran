# 小豆通过 Wi-Fi 调用 GLM-5.3

开发板使用已保存的 Wi-Fi 联网，ESP-Claw 的 openai_compatible 后端直接向腾讯云 TokenHub 的 HTTPS 接口提交随机加法题。固件使用 ESP-IDF 的 CA 证书包验证服务端，读回回复并核对答案。电脑仅用于首次配置或串口验收；日常从桌面点开小豆，按住说话并松开发送。

在已激活 ESP-IDF 的仓库根目录执行：

```sh
git submodule update --init third_party/esp-claw
idf.py -p PORT build flash
python scripts/direct-model.py PORT --provision ~/.config/youran/tokenhub.key
```

将 PORT 替换为板子实际串口。凭证文件只包含有权调用 glm-5.3 的 TokenHub API Key。配置工具将它写入专用 xd_model NVS 分区；无需重新编译，普通固件升级保留此分区。当前开发板配置使用未加密 NVS。

从桌面打开小豆并关闭串口 monitor 后，可用以下命令单独触发原有模型直连自检并观察板端校验：

```sh
python scripts/direct-model.py PORT
```

成功时输出 XD_RESULT PASS 及校验答案。没有凭证时可以发起匿名请求验证网络和服务响应，屏幕显示配置 API Key 的提示。模型推理按 TokenHub 账户配置计费。[腾讯云 GLM 调用指南](https://cloud.tencent.com/document/product/1823/132061)

## 2026-12-01 真机验收

在 ESP32-S3-Touch-AMOLED-1.75C 的专用分区配置 TokenHub 凭证后，设备经 Wi-Fi 直连调用 GLM-5.3。串口仅触发测试并读取结果。设备生成 184 + 738，TLS 证书校验通过，收到回复 922 并在板端校验通过。

## 端侧自由中文听写选型，2026-12-01

小豆要求设备只向 GLM 发送识别后的文字。小智的手动监听模式可以参考。其 WebSocket 协议要求客户端上传 Opus 音频，由服务器通过 `stt` 消息返回识别文本，并下发语音供客户端播放。[小智协议](https://github.com/78/xiaozhi-esp32/blob/main/docs/websocket.md)

在 ESP32-S3-Touch-AMOLED-1.75C 上，将合成的「明天下午我要去北京看朋友」转为 16 kHz 单声道有符号 16 位 PCM，按模型返回的帧长直接送入 mn7_cn。初始化时设置超时为 6000 ms，日志显示搜索模式 2。音频末尾补零至总输入 9 秒，分别在超时和最后一帧读取 get_results，两个时点的 string 和 raw_string 均为空。本次验证绕过麦克风，检验的是解码器。这条路径未通过自由中文听写验收。乐鑫将 MultiNet 定位于离线命令识别。[ESP-SR 说明](https://github.com/espressif/esp-sr)

早期版本曾在板上用 ESP-TTS 朗读 GLM 回复。当前版本使用绑定的小智智能体进行语音对话。


## 在线语音与设备绑定

首次联网时，小豆通过 HTTPS 请求小智设备服务。若屏幕显示六位码，在小智控制台进入目标智能体，选择添加设备并输入完整验证码。设备使用保存在 NVS 的 UUID 与自身的设备标识，绑定后再次开机会自动检查状态。[小智控制台](https://xiaozhi.me/console/agents)

打开小豆，按住按钮说话，松开发送。设备以 16 kHz 录入最长 15 秒的音频，通过 WebSocket 将 Opus 音频发给已绑定的小智智能体。一次对话同时产生语音和图文卡片。

- **语音**由小智完成识别、对话和合成。开发板按服务端协商的采样率解码下行 Opus，边接收边播放。点卡片中的「重播」可以重播本轮已播完的小智原声。
- **屏幕**使用同一轮的用户转写（`stt.text`）和小智逐句下发的播报原文（`tts.sentence_start.text`）。收到 `tts.stop` 并收齐两者后，端侧 ESP-Claw 把它们一起发给 GLM-5.3。GLM 选择天气、步骤、列表或段落。端侧根据返回的布局生成 LVGL Plus A2UI 全屏卡片。即使 GLM 返回其他文字或请求失败，卡片仍可用原文显示。最近三轮已显示的问答保存在内存中。

天气概览突出显示地点、时段、温度和对应的本地天气插画。风况、湿度、体感温度和出行建议仅在播报中有对应文字时出现。「查看原文」可来回切换完整答复和概览。多时段或多地点预报可用「切换」浏览至多四组，每组读数须出现在该组对应的原文中。分步回答按原句分组，可用「上一步」「下一步」翻页。长文区域可滚动，操作按钮固定在底部。

轻点关闭按钮或短按 BOOT 键可回到说话按钮，正在播放的回复会继续。长按 BOOT 键一秒返回桌面并停止当前语音。设备升级沿用原分区和绑定凭证。[小智 WebSocket 协议](https://github.com/78/xiaozhi-esp32/blob/main/docs/websocket.md)

小智 WebSocket 和 GLM HTTPS 请求可能同时占用 TLS 缓冲区。新构建默认启用 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`。沿用旧 `sdkconfig` 的开发环境可在 `idf.py menuconfig` 的 mbedTLS 内存分配设置中选择外部 RAM 后重新构建。

激活客户端基于 Waveshare ESP32-S3-Touch-AMOLED 示例的 XiaozhiActivationClient（Apache-2.0）。语音连接使用小智 OTA 返回的设备专属 WebSocket 配置。小智令牌和 TokenHub 密钥用于各自服务。

### 板端验证记录

- 情境卡片在 466 × 466 圆屏上验证。「北京今天的天气怎么样」音频样本经小智和 GLM 生成天气概览，已核对板端渲染截图、原文切换及原声重播。另用固定答复验证两期预报切换、缺乏原文依据的指标剔除，以及步骤前后翻页。另一次 GLM 返回空内容时，设备显示了原文。

- 云端语音版本在板上调用小智和 GLM-5.3，使用「北京今天的天气怎么样」的普通话 PCM 样本。逐字核对本轮转写、传给 GLM 的问题与答复，以及 A2UI 实际创建的 LVGL 文本标签，确认卡片保留播报原文。首次播放与重播均向音频驱动写入 1,382,400 字节 PCM。测试样本替代麦克风输入，听感需另做真人验收。
- 设备经 Wi-Fi 取得验证码。控制台绑定后，设备重启再次获得 WebSocket 配置并成功完成 hello 握手。
- 测试固件将 16 kHz PCM 样本送入相同的板端 Opus 编码和 WebSocket 上传流程，小智返回「明天下午我要去北京看朋友。」。GLM 请求成功，A2UI 渲染成功。
- 早期本地播报版本的麦克风声学回放测试通过按压和松开事件触发，板端依次报告 STT、GLM、A2UI 和 TTS 完成。该次扬声器回放的彩虹问题被误识为「现在一万。」。这项检查验证了链路顺序，近场真人识别准确率和主观听感仍需单独验收。正式固件已移除自动按压和样本输入，并在录音端增加启动瞬态过滤和限幅增益。

## 语音保存设备文件

按住按钮说「把“明天出发”保存到设备文件“星辰.txt”」，或说「读出设备上的“星辰.txt”」。小智通过当前设备的 MCP 连接调用 `self.files.write_text` 或 `self.files.read_text`，工具结果返回到本轮对话。GLM 继续负责回复卡片的排版。

文本文件保存在独立的 512 KiB SPIFFS 分区 `xd_files`，设备挂载点为 `/xiaodou`。首次升级须用 `idf.py flash` 更新分区表。日常烧录固件会保留已写文件。文件名含 `.txt` 后缀共最多 30 个 UTF-8 字节，正文最多 2048 字节。相同文件名和正文可重复保存，不同正文需改用新文件名。
