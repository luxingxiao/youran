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
- **屏幕**使用同一轮的用户转写（`stt.text`）和小智下发的播报原文（`tts.sentence_start.text`）。收齐文本并收到 `tts.stop` 后，设备通过 ESP-Claw 向 GLM-5.3 发送问题、播报原文和最近三轮问答。模型判断意图，生成小屏应用。页面上的按钮可以直接改变本地状态，也可以把当前操作和页面内容交回 GLM 生成下一页。模型无法返回有效页面时，小豆尝试显示本轮小智的播报原文。

主页和结果页都可以按住说话。按下即停止旧语音、取消旧推理并开始新录音，松开发送。在结果页轻点关闭或短按 BOOT 键返回小豆主页。长按 BOOT 一秒返回桌面。[小智 WebSocket 协议](https://github.com/78/xiaozhi-esp32/blob/main/docs/websocket.md)

### 端侧生成界面与 Flash 生命周期

GLM 可以返回 `dashboardXml` 与 `modelXml`，也可以返回标准 A2UI `createSurface` 消息。后者由 LVGL Plus 编译成布局和模型 XML。固件把两份 XML 写入 256 KiB 的 SPIFFS 临时分区 `xd_ui`，再通过 LVGL Plus 原生读取器从文件创建界面。每次写入前清除遗留文件，解析结束即删除本次文件。点击、翻格、标旗等本地状态变化只更新内存。首次升级使用 `idf.py flash` 同时更新分区表。[LVGL Plus A2UI 协议](https://github.com/luxingxiao/lvglplus/blob/6402bddfabdc5f3e33fa9baffbd70bdb7ac847ee/docs/lvglplus/a2ui.md)

说「我想玩扫雷」时，模型可以指定标题、雷数和带棋盘插槽的页面 XML。设备将插槽展开成 4 × 4 个 A2UI 按钮，首击安全，空白区域自动展开，支持标旗、胜负判断和重玩。其他意图可以使用 LVGL Plus 的文本、图片、布局、导航、数据绑定和命令。涉及设备外部服务的操作取决于已接入的工具。

小智 WebSocket 和 GLM HTTPS 请求可能同时占用 TLS 缓冲区。新构建默认启用 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`。沿用旧 `sdkconfig` 的开发环境可在 `idf.py menuconfig` 的 mbedTLS 内存分配设置中选择外部 RAM 后重新构建。

激活客户端基于 Waveshare ESP32-S3-Touch-AMOLED 示例的 XiaozhiActivationClient（Apache-2.0）。语音连接使用小智 OTA 返回的设备专属 WebSocket 配置。小智令牌和 TokenHub 密钥用于各自服务。

### 2026-12-02 断网状态下的板端交互验证

ESP32-S3 测试固件使用固定输入，保留正式版本的 XML 线程、SPIFFS、LVGL 按钮回调、Opus 解码和音频驱动。按压和点击通过 LVGL 事件注入。

| 场景 | 板端观测 |
| --- | --- |
| 加载扫雷 XML | LVGL Plus 从 Flash 读取 3265 字节布局和 966 字节模型，挂载了输入指定的页面。回读后检查两个文件均已删除。 |
| 操作棋盘 | 初始有 16 个未翻格。点首格后显示邻雷数或展开空白区域。重玩恢复 16 个未翻格，切换标旗后点格显示 F，返回主页后页面已释放。 |
| 播放中按住说话 | 向生产重播路径送入约 5 秒的 Opus 语音。扬声器驱动开始写入 PCM 后触发结果页的按下事件，一次实测在 15.4 毫秒后释放音频设备。 |

该次测试设备持续报告 Wi-Fi 201（找不到接入点）。最近这次测试的在线小智回复、GLM 在途取消及当轮模型生成页面仍待联网复测。

### 历史固件的板端验证记录

- 情境卡片在 466 × 466 圆屏上验证。「北京今天的天气怎么样」音频样本经小智和 GLM 生成天气概览，已核对板端渲染截图、原文切换及原声重播。另用固定答复验证两期预报切换、缺乏原文依据的指标剔除，以及步骤前后翻页。另一次 GLM 返回空内容时，设备显示了原文。

- 云端语音版本在板上调用小智和 GLM-5.3，使用「北京今天的天气怎么样」的普通话 PCM 样本。逐字核对本轮转写、传给 GLM 的问题与答复，以及 A2UI 实际创建的 LVGL 文本标签，确认卡片保留播报原文。首次播放与重播均向音频驱动写入 1,382,400 字节 PCM。测试样本替代麦克风输入，听感需另做真人验收。
- 设备经 Wi-Fi 取得验证码。控制台绑定后，设备重启再次获得 WebSocket 配置并成功完成 hello 握手。
- 测试固件将 16 kHz PCM 样本送入相同的板端 Opus 编码和 WebSocket 上传流程，小智返回「明天下午我要去北京看朋友。」。GLM 请求成功，A2UI 渲染成功。
- 早期本地播报版本的麦克风声学回放测试通过按压和松开事件触发，板端依次报告 STT、GLM、A2UI 和 TTS 完成。该次扬声器回放的彩虹问题被误识为「现在一万。」。这项检查验证了链路顺序，近场真人识别准确率和主观听感仍需单独验收。正式固件已移除自动按压和样本输入，并在录音端增加启动瞬态过滤和限幅增益。

## 语音保存设备文件

按住按钮说「把“明天出发”保存到设备文件“星辰.txt”」，或说「读出设备上的“星辰.txt”」。小智通过当前设备的 MCP 连接调用 `self.files.write_text` 或 `self.files.read_text`，工具结果返回到本轮对话。GLM 继续负责回复卡片的排版。

文本文件保存在独立的 512 KiB SPIFFS 分区 `xd_files`，设备挂载点为 `/xiaodou`。首次升级须用 `idf.py flash` 更新分区表。日常烧录固件会保留已写文件。文件名含 `.txt` 后缀共最多 30 个 UTF-8 字节，正文最多 2048 字节。相同文件名和正文可重复保存，不同正文需改用新文件名。
