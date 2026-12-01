# 小豆通过 Wi-Fi 调用 GLM-5.3

开发板使用已保存的 Wi-Fi 联网，ESP-Claw 的 openai_compatible 后端直接向腾讯云 TokenHub 的 HTTPS 接口提交随机加法题。固件使用 ESP-IDF 的 CA 证书包验证服务端，读回回复并核对答案。电脑仅用于首次配置或串口验收；日常使用从小豆界面点击「验证直连模型」。

在已激活 ESP-IDF 的仓库根目录执行：

```sh
git submodule update --init third_party/esp-claw
idf.py -p PORT build flash
python scripts/direct-model.py PORT --provision ~/.config/youran/tokenhub.key
```

将 PORT 替换为板子实际串口。凭证文件只包含有权调用 glm-5.3 的 TokenHub API Key。配置工具将它写入专用 xd_model NVS 分区；无需重新编译，普通固件升级保留此分区。当前开发板配置使用未加密 NVS。

关闭串口 monitor 后，可用以下命令代替点击按钮并观察板端校验：

```sh
python scripts/direct-model.py PORT
```

成功时输出 XD_RESULT PASS 及校验答案。没有凭证时可以发起匿名请求验证网络和服务响应，屏幕显示配置 API Key 的提示。模型推理按 TokenHub 账户配置计费。[腾讯云 GLM 调用指南](https://cloud.tencent.com/document/product/1823/132061)

## 2026-12-01 真机验收

在 ESP32-S3-Touch-AMOLED-1.75C 的专用分区配置 TokenHub 凭证后，设备经 Wi-Fi 直连调用 GLM-5.3。串口仅触发测试并读取结果。设备生成 184 + 738，TLS 证书校验通过，收到回复 922 并在板端校验通过。
