#include "file_tool.hpp"
#include "esp_partition.h"
#include "esp_spiffs.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sys/stat.h>

namespace {
constexpr char label[] = "xd_files", root[] = "/xiaodou";
constexpr char temp[] = "/xiaodou/.creating";
constexpr size_t max_text = 2048;
std::mutex file_lock;
const char *field(const cJSON *o, const char *k) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, k));
}
bool mountFiles() {
    if (esp_spiffs_mounted(label))
        return true;
    auto *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, label);
    if (!part)
        return false;
    esp_vfs_spiffs_conf_t cfg{};
    cfg.base_path = root;
    cfg.partition_label = label;
    cfg.max_files = 3;
    if (esp_vfs_spiffs_register(&cfg) == ESP_OK)
        return true;
    // Only initialize a completely erased volume. Never format existing user files on a mount error.
    uint8_t page[512];
    for (size_t i = 0; i < part->size; i += sizeof(page)) {
        if (esp_partition_read(part, i, page, sizeof(page)) != ESP_OK ||
            !std::all_of(std::begin(page), std::end(page), [](uint8_t b) { return b == 0xff; }))
            return false;
    }
    cfg.format_if_mount_failed = true;
    return esp_vfs_spiffs_register(&cfg) == ESP_OK;
}
bool validName(const std::string &name) {
    if (name.size() <= 4 || name.size() > CONFIG_SPIFFS_OBJ_NAME_LEN - 2 || name.front() == '.' ||
        name.compare(name.size() - 4, 4, ".txt") != 0)
        return false;
    for (unsigned char c : name)
        if (c < ' ' || c == 127 || c == '/' || c == '\\')
            return false;
    return true;
}
bool accessFile(bool write, const cJSON *args, std::string &reply) {
    auto *filename = field(args, "filename"), *text = field(args, "text");
    if (!filename || !validName(filename)) {
        reply = "文件名须为不含目录的短 .txt 名称";
        return false;
    }
    if (write && (!text || !*text || strlen(text) > max_text)) {
        reply = "正文须为 1 至 2048 字节";
        return false;
    }
    std::lock_guard<std::mutex> guard(file_lock);
    reply = "设备文件存储不可用";
    if (!mountFiles())
        return false;
    std::string path = std::string(root) + "/" + filename;
    struct stat st{};
    if (stat(path.c_str(), &st) == 0) {
        if (st.st_size < 0 || st.st_size > max_text)
            return false;
        FILE *f = fopen(path.c_str(), "rb");
        if (!f)
            return false;
        std::string saved(st.st_size, '\0');
        bool ok = fread(saved.data(), 1, saved.size(), f) == saved.size() && !ferror(f);
        if (fclose(f) != 0 || !ok)
            return false;
        if (!write) {
            reply = std::move(saved);
            return true;
        }
        if (saved != text) {
            reply = "已有同名文件，请换一个文件名";
            return false;
        }
    } else {
        if (errno != ENOENT)
            return false;
        if (!write) {
            reply = "文件不存在";
            return false;
        }
        FILE *f = fopen(temp, "wb");
        if (!f)
            return false;
        size_t n = strlen(text);
        bool ok = fwrite(text, 1, n, f) == n && fflush(f) == 0;
        if (fclose(f) != 0 || !ok || rename(temp, path.c_str()) != 0) {
            remove(temp);
            return false;
        }
    }
    reply = "已保存 " + std::string(filename);
    return true;
}
void addTool(cJSON *tools, bool write) {
    auto *tool = cJSON_CreateObject();
    cJSON_AddItemToArray(tools, tool);
    cJSON_AddStringToObject(tool, "name", write ? "self.files.write_text" : "self.files.read_text");
    cJSON_AddStringToObject(tool, "description",
                            write ? "用户要求在设备上保存笔记或写文件时调用。创建 UTF-8 "
                                    "文本文件，正文不超过2048字节，不覆盖不同内容。"
                                  : "用户要求打开或读出指定的设备文本文件时调用。");
    auto *schema = cJSON_AddObjectToObject(tool, "inputSchema");
    cJSON_AddStringToObject(schema, "type", "object");
    auto *props = cJSON_AddObjectToObject(schema, "properties");
    auto *required = cJSON_AddArrayToObject(schema, "required");
    auto prop = [&](const char *key, const char *desc) {
        auto *p = cJSON_AddObjectToObject(props, key);
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddStringToObject(p, "description", desc);
        cJSON_AddItemToArray(required, cJSON_CreateString(key));
    };
    prop("filename", "不含目录的短文件名，含 .txt 后缀，最多30字节");
    if (write)
        prop("text", "用户要保存的正文");
}
} // namespace
std::string xd_file_rpc(const cJSON *req, const std::string &session) {
    const char *method = field(req, "method");
    auto *id = cJSON_GetObjectItemCaseSensitive(req, "id");
    if (!method || (!cJSON_IsNumber(id) && !cJSON_IsString(id)))
        return {};
    auto *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "type", "mcp");
    cJSON_AddStringToObject(out, "session_id", session.c_str());
    auto *rpc = cJSON_AddObjectToObject(out, "payload");
    cJSON_AddStringToObject(rpc, "jsonrpc", "2.0");
    cJSON_AddItemToObject(rpc, "id", cJSON_Duplicate(id, 0));
    auto *params = cJSON_GetObjectItemCaseSensitive(req, "params");
    if (!strcmp(method, "initialize")) {
        cJSON_AddItemToObject(
            rpc, "result",
            cJSON_Parse(
                R"({"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":"xiaodou","version":"1"}})"));
    } else if (!strcmp(method, "tools/list")) {
        auto *tools = cJSON_AddArrayToObject(cJSON_AddObjectToObject(rpc, "result"), "tools");
        if (!field(params, "cursor") || !*field(params, "cursor")) {
            addTool(tools, true);
            addTool(tools, false);
        }
    } else if (!strcmp(method, "tools/call")) {
        const char *name = field(params, "name");
        bool write = name && !strcmp(name, "self.files.write_text");
        std::string reply = "未知设备文件工具";
        bool ok = (write || (name && !strcmp(name, "self.files.read_text"))) &&
                  accessFile(write, cJSON_GetObjectItemCaseSensitive(params, "arguments"), reply);
        auto *result = cJSON_AddObjectToObject(rpc, "result");
        cJSON_AddBoolToObject(result, "isError", !ok);
        auto *item = cJSON_CreateObject();
        cJSON_AddItemToArray(cJSON_AddArrayToObject(result, "content"), item);
        cJSON_AddStringToObject(item, "type", "text");
        cJSON_AddStringToObject(item, "text", reply.c_str());
        printf("XD_FILE %s success=%d\n", write ? "write" : "read", ok);
    } else {
        auto *error = cJSON_AddObjectToObject(rpc, "error");
        cJSON_AddNumberToObject(error, "code", -32601);
        cJSON_AddStringToObject(error, "message", "Method not found");
    }
    char *wire = cJSON_PrintUnformatted(out);
    std::string serialized = wire ? wire : "";
    cJSON_free(wire);
    cJSON_Delete(out);
    return serialized;
}
