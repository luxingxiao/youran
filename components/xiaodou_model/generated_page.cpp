#include "generated_page.hpp"
#include "app_support.hpp"
#include "assets/weather_icons.h"
#include "cJSON.h"
#include "esp_random.h"
#include "esp_spiffs.h"
#include "freertos/idf_additions.h"
#include "lvglplus_source_native.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <unistd.h>

namespace {
constexpr char layoutFile[] = "/xd-ui/view.xml", modelFile[] = "/xd-ui/model.xml";
constexpr char styles[] = R"(<styles>
<style name="page" width="100%" height="100%" scroll="vertical" padding="4" gap="4" bg="#10283d"/>
<style name="heading" width="100%" height="content" color="#91e0bc" font="xiaodou"/>
<style name="body" width="100%" height="content" color="#f3f7f5" font="xiaodou"/>
<style name="control" height="36" bg="#266458" color="#ffffff" font="xiaodou" radius="8"/>
<style name="cell" width="20%" height="32" padding="1" bg="#27546a" color="#ffffff" radius="6" font="xiaodou"/>
</styles>)";
struct Asset {
    const char *name, *path;
};
constexpr Asset assets[] = {{"unknown", "A:w/unknown.png"}, {"sun", "A:w/sun.png"},
                            {"cloud", "A:w/cloud.png"},     {"overcast", "A:w/overcast.png"},
                            {"rain", "A:w/rain.png"},       {"thunder", "A:w/thunder.png"},
                            {"snow", "A:w/snow.png"},       {"fog", "A:w/fog.png"}};
const char *imagePath(void *, const char *id) {
    for (auto &asset : assets)
        if (!strcmp(asset.name, id))
            return asset.path;
    return nullptr;
}
std::atomic<unsigned> generation{};
unsigned compiling = 0; // Only the serialized XML worker accesses this token.
bool superseded() { return generation.load() != compiling; }
bool clean() {
    auto removeFile = [](const char *p) { return unlink(p) == 0 || errno == ENOENT; };
    bool viewRemoved = removeFile(layoutFile);
    return removeFile(modelFile) && viewRemoved;
}
bool writeXml(const char *path, const char *xml) {
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    size_t size = strlen(xml);
    bool ok = size <= 32768 && fwrite(xml, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}
int readXml(void *user, char *dst, size_t cap) {
    if (superseded())
        return -1;
    auto *f = static_cast<FILE *>(user);
    int bytes = fread(dst, 1, cap, f);
    return ferror(f) ? -1 : bytes;
}
lvp_source *loadXml(const char *manifest, const char *layout, const char *model, char *error, size_t cap) {
    if (superseded())
        return nullptr;
    if (!esp_spiffs_mounted("xd_ui")) {
        esp_vfs_spiffs_conf_t cfg{};
        cfg.base_path = "/xd-ui";
        cfg.partition_label = "xd_ui";
        cfg.max_files = 2;
        cfg.format_if_mount_failed = true; // Dedicated disposable XML volume.
        if (esp_vfs_spiffs_register(&cfg) != ESP_OK)
            return nullptr;
    }
    lvp_source *source = nullptr;
    if (clean() && writeXml(layoutFile, layout) && writeXml(modelFile, model)) {
        FILE *ui = fopen(layoutFile, "rb"), *data = fopen(modelFile, "rb");
        if (ui && data)
            source =
                lvp_source_load_readers(manifest, {ui, readXml}, {data, readXml}, {}, nullptr, error, cap);
        if (ui)
            fclose(ui);
        if (data)
            fclose(data);
    }
    if (!clean()) {
        lvp_source_destroy(source);
        return nullptr;
    }
    if (source)
        printf("XD_XML loaded layout=%u model=%u cleaned=1\n", unsigned(strlen(layout)),
               unsigned(strlen(model)));
    return source;
}
std::string printJson(cJSON *j) {
    char *p = cJSON_PrintUnformatted(j);
    std::string s(p ? p : "");
    cJSON_free(p);
    return s;
}
// The upstream XML compiler validates tags, bindings and expressions. Keep
// model input shallow before handing it to the recursive cJSON parser.
bool boundedEnvelope(const std::string &s) {
    if (s.size() > LVP_A2UI_MAX_FRAME)
        return false;
    int depth = 0;
    bool quoted = false, escaped = false;
    for (char c : s) {
        if (escaped) {
            escaped = false;
            continue;
        }
        if (quoted && c == '\\') {
            escaped = true;
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
            continue;
        }
        if (quoted)
            continue;
        if ((c == '{' || c == '[') && ++depth > 24)
            return false;
        if ((c == '}' || c == ']') && --depth < 0)
            return false;
    }
    return !quoted && !depth;
}
lvp_command_status nativeAction(const char *command, uint32_t, void *user) {
    auto *page = static_cast<GeneratedPage *>(user);
    auto *message = cJSON_CreateObject();
    auto *action = cJSON_AddObjectToObject(message, "action");
    cJSON_AddStringToObject(action, "name", command);
    auto *data = cJSON_AddObjectToObject(action, "context");
    auto *schema = lvp_get_schema(page->context);
    for (unsigned i = 0; data && i < schema->signal_count; ++i) {
        auto *v = lvp_get(page->context, i);
        auto &signal = schema->signals[i];
        if (signal.type == LVP_STRING)
            cJSON_AddStringToObject(data, signal.name, v->text);
        else
            cJSON_AddNumberToObject(data, signal.name, v->number);
    }
    page->action = printJson(message);
    cJSON_Delete(message);
    return page->action.empty() ? LVP_COMMAND_FAILED : LVP_COMMAND_SUCCEEDED;
}
int present(void *user, lvp_context *ctx) {
    static_cast<GeneratedPage *>(user)->context = ctx;
    return 1;
}
const char *timestamp(void *) {
    static char date[32];
    time_t now = time(nullptr);
    struct tm utc;
    return gmtime_r(&now, &utc) && strftime(date, sizeof(date), "%FT%TZ", &utc) ? date : nullptr;
}
int send(void *user, const char *message, const char *) {
    auto *page = static_cast<GeneratedPage *>(user);
    // Error envelopes emitted during validation are not user interactions.
    if (!page->context)
        return 0;
    page->action = message;
    return 1;
}
// Check controls on the initial page; navigation targets are validated by the native loader.
bool hasLocalInput(const lvp_schema &schema) {
    for (unsigned i = 0; i < schema.node_count; ++i) {
        const auto &node = schema.nodes[i];
        unsigned root = i;
        while (schema.nodes[root].parent >= 0) root = unsigned(schema.nodes[root].parent);
        if (strcmp(schema.nodes[root].id, schema.initial_page)) continue;
        for (unsigned j = 0; j < node.binding_count; ++j)
            if (node.bindings[j].two_way) return true;
        if (node.kind == 2)
            for (unsigned j = 0; j < node.property_count; ++j)
                if (!strcmp(node.properties[j].name, "navigate") &&
                    strcmp(node.properties[j].value, schema.initial_page)) return true;
        if (!node.command || !*node.command) continue;
        for (unsigned j = 0; j < schema.command_count; ++j)
            if (schema.commands[j].signal >= 0 && !strcmp(node.command, schema.commands[j].name))
                return true;
        if (schema.program)
            for (unsigned j = 0; j < schema.program->action_count; ++j)
                if (!strcmp(node.command, schema.program->actions[j].name)) return true;
    }
    return false;
}
struct Job {
    unsigned generation;
    std::string envelope;
    ReplyCard fallback;
    int width, height;
    bool expectApp;
};
std::mutex lock;
bool workerRunning = false;
std::unique_ptr<Job> pending;
std::unique_ptr<GeneratedPage> ready;
void worker(void *) {
    for (;;) {
        std::unique_ptr<Job> job;
        {
            std::lock_guard<std::mutex> guard(lock);
            job = std::move(pending);
            if (!job) {
                workerRunning = false;
                break;
            }
            compiling = job->generation;
        }
        auto page = std::make_unique<GeneratedPage>();
        page->fallback = std::move(job->fallback);
        page->compile(std::move(job->envelope), job->width, job->height, job->expectApp);
        std::lock_guard<std::mutex> guard(lock);
        if (job->generation == generation)
            ready = std::move(page);
    }
    vTaskDeleteWithCaps(nullptr);
}
} // namespace

void GeneratedPage::registerAssets() {
    lvp_ui_register_font("xiaodou", &lv_font_zh_cn_20);
    for (size_t i = 0; i < sizeof(assets) / sizeof(*assets); ++i)
        lvp_ui_register_image(assets[i].path, &weather_icons[i]);
}
bool GeneratedPage::request(std::string envelope, ReplyCard fallback, int width, int height, bool expectApp) {
    std::lock_guard<std::mutex> guard(lock);
    ready.reset();
    pending.reset(new Job{++generation, std::move(envelope), std::move(fallback), width, height, expectApp});
    if (workerRunning)
        return true;
    workerRunning = xTaskCreateWithCaps(worker, "xd_xml", 16384, nullptr, 3, nullptr,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == pdPASS;
    if (!workerRunning)
        pending.reset();
    return workerRunning;
}
void GeneratedPage::cancel() {
    std::lock_guard<std::mutex> guard(lock);
    ++generation;
    pending.reset();
    ready.reset();
}
std::unique_ptr<GeneratedPage> GeneratedPage::take() {
    std::lock_guard<std::mutex> guard(lock);
    return std::move(ready);
}
GeneratedPage::~GeneratedPage() {
    lvp_a2ui_destroy(session_);
    lvp_source_destroy(native_);
}
// Keep the model's dashboard around the playable controls emitted by the A2UI
// compiler. Its command IDs and signal bindings still belong to the A2UI session.
lvp_source *GeneratedPage::loadCompiled(void *user, const char *manifest, const char *xml, const char *model,
                                        char *error, size_t size) {
    auto &shell = static_cast<GeneratedPage *>(user)->gameLayout_;
    constexpr char marker[] = "<panel id='minefield'/>";
    if (!shell.empty()) {
        auto slot = shell.find(marker);
        const char *page = strstr(xml, "<page ");
        const char *start = page ? strchr(page, '>') : nullptr;
        const char *end = start ? strstr(start, "</page>") : nullptr;
        if (slot != std::string::npos && start && end) {
            std::string dashboard(shell);
            dashboard.replace(slot, sizeof(marker) - 1, start + 1, end - start - 1);
            auto headerEnd = dashboard.find('>');
            if (headerEnd != std::string::npos) {
                dashboard.insert(headerEnd + 1, styles);
                auto *source = loadXml(manifest, dashboard.c_str(), model, error, size);
                if (source)
                    return source;
            }
        }
    }
    return loadXml(manifest, xml, model, error, size);
}
bool GeneratedPage::compile(std::string response, int width, int height, bool expectApp) {
    lvp_a2ui_config cfg{uint16_t(width), uint16_t(height), this, present, timestamp, send};
    lvp_a2ui_resources resources{styles, imagePath, loadCompiled};
    session_ = lvp_a2ui_create_with_resources(&cfg, &resources);
    if (!session_)
        return false;
    if (!boundedEnvelope(response))
        response.clear();
    auto *json = cJSON_ParseWithOpts(response.c_str(), nullptr, true);
    const char *intent = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "intent"));
    const char *xml = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "dashboardXml"));
    const char *model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "modelXml"));
    char error[128]{};
    const bool minesweeper = intent && !strcmp(intent, "minesweeper");
    application = expectApp || (intent && !strcmp(intent, "application"));
    if (xml && model && !minesweeper) {
        char manifest[140];
        snprintf(manifest, sizeof(manifest),
                 R"({"formatVersion":1,"lvglVersion":"9.5.0","targets":[{"width":%d,"height":%d}]})", width,
                 height);
        native_ = loadXml(manifest, xml, model, error, sizeof(error));
        if (native_) {
            context = lvp_source_context(native_);
            const auto *schema = lvp_get_schema(context);
            if (schema->node_count > 64 || schema->signal_count > 32)
                snprintf(error, sizeof(error), "limit: 64 nodes and 32 signals");
            else if (application && !hasLocalInput(*schema))
                snprintf(error, sizeof(error), "no visible control bound to a local action or writable signal");
            else {
                lvp_set_command_handler(context, nativeAction, this);
                envelope = std::move(response);
                cJSON_Delete(json);
                return true;
            }
            lvp_source_destroy(native_);
            native_ = nullptr;
            context = nullptr;
        }
    }
    if (minesweeper) {
        if (xml)
            gameLayout_ = xml;
        auto *count = cJSON_GetObjectItemCaseSensitive(json, "mines");
        mines_ = cJSON_IsNumber(count) ? std::clamp(count->valueint, 1, 6) : 3;
        game_.reset(esp_random(), mines_);
        response = boardEnvelope(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "title")));
        gameActive_ = true;
    }
    cJSON_Delete(json);
    if ((!application || minesweeper) && !response.empty() &&
        lvp_a2ui_receive(session_, response.data(), response.size(), error, sizeof(error)) == LVP_OK &&
        context) {
        envelope = std::move(response);
        return true;
    }
    gameActive_ = false;
    if (superseded())
        return false;
    if (application) {
        envelope = std::move(response);
        validationError = *error ? error : "return dashboardXml and modelXml with working controls";
        return false;
    }
    usedFallback = true;
    gameLayout_.clear();
    lvp_a2ui_destroy(session_);
    session_ = lvp_a2ui_create_with_resources(&cfg, &resources);
    return session_ && fallback.render(session_) && context;
}
void GeneratedPage::stylePages(lvp_ui *view) const {
    const auto *schema = lvp_get_schema(context);
    auto prop = [](const lvp_node_def &node, const char *key) {
        for (unsigned j = 0; j < node.property_count; ++j)
            if (!strcmp(node.properties[j].name, key)) return node.properties[j].value;
        return "";
    };
    for (unsigned i = 0; i < schema->node_count; ++i) {
        const auto &node = schema->nodes[i];
        if (node.kind != 0) continue;
        auto *obj = static_cast<lv_obj_t *>(lvp_ui_object(view, node.id));
        if (!obj) continue;
        if (node.parent >= 0) {
            if (!*prop(node, "direction")) continue;
            bool widthBound = false, heightBound = false;
            for (unsigned j = 0; j < node.binding_count; ++j) {
                widthBound |= node.bindings[j].property == LVP_BIND_WIDTH;
                heightBound |= node.bindings[j].property == LVP_BIND_HEIGHT;
            }
            const auto &parent = schema->nodes[node.parent];
            // LVGL's fixed default panel size clips unspecified rows and columns.
            if (!*prop(node, "width") && !widthBound)
                lv_obj_set_width(obj, !strcmp(prop(parent, "direction"), "row") ? LV_SIZE_CONTENT : LV_PCT(100));
            if (!*prop(node, "height") && !heightBound) lv_obj_set_height(obj, LV_SIZE_CONTENT);
            if (parent.parent < 0 && !strcmp(prop(node, "height"), "100%") &&
                !strcmp(prop(node, "direction"), "column") && !*prop(node, "scroll")) {
                lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_scroll_dir(obj, LV_DIR_VER);
            }
            continue;
        }
        bool background = false, foreground = false;
        for (unsigned j = 0; j < node.property_count; ++j) {
            background |= !strcmp(node.properties[j].name, "bg");
            foreground |= !strcmp(node.properties[j].name, "color");
        }
        for (unsigned j = 0; j < node.binding_count; ++j) {
            background |= node.bindings[j].property == LVP_BIND_BG;
            foreground |= node.bindings[j].property == LVP_BIND_COLOR;
        }
        if (!background) lv_obj_set_style_bg_color(obj, lv_color_hex(0x10283d), 0);
        if (!foreground) {
            auto bg = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
            lv_obj_set_style_text_color(obj, lv_color_brightness(bg) < 128 ? lv_color_white() : lv_color_black(), 0);
        }
    }
}
std::string GeneratedPage::boardData() const {
    auto *obj = cJSON_CreateObject();
    for (int i = 0; i < Minefield::cells; ++i)
        cJSON_AddStringToObject(obj, ("c" + std::to_string(i)).c_str(), game_.label(i));
    const char *status = game_.state == Minefield::Lost  ? "踩雷了"
                         : game_.state == Minefield::Won ? "你赢了"
                         : game_.flagging                ? "标旗模式"
                                                         : "翻格模式";
    cJSON_AddStringToObject(obj, "status", status);
    auto json = printJson(obj);
    cJSON_Delete(obj);
    return json;
}
std::string GeneratedPage::boardEnvelope(const char *title) {
    auto *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "version", "1.0");
    auto *surface = cJSON_AddObjectToObject(msg, "createSurface");
    cJSON_AddStringToObject(surface, "surfaceId", "mine");
    cJSON_AddStringToObject(surface, "catalogId", LVP_A2UI_CARD_CATALOG);
    auto *nodes = cJSON_AddArrayToObject(surface, "components");
    auto node = [&](const std::string &id, const char *kind, const char *style) {
        auto *n = cJSON_CreateObject();
        cJSON_AddItemToArray(nodes, n);
        cJSON_AddStringToObject(n, "id", id.c_str());
        cJSON_AddStringToObject(n, "component", kind);
        if (style)
            cJSON_AddStringToObject(n, "style", style);
        return n;
    };
    auto add = [](cJSON *parent, const std::string &id) {
        cJSON_AddItemToArray(parent, cJSON_CreateString(id.c_str()));
    };
    auto *children = cJSON_AddArrayToObject(node("root", "Column", "page"), "children");
    add(children, "title");
    cJSON_AddStringToObject(node("title", "Text", "heading"), "text",
                            title && strlen(title) <= 48 ? title : "扫雷");
    auto button = [&](cJSON *row, const std::string &id, const char *caption, const char *event, int cell) {
        add(row, id);
        auto *b = node(id, "Button", cell >= 0 ? "cell" : "control");
        auto label = id + "Label";
        cJSON_AddStringToObject(b, "child", label.c_str());
        auto *act = cJSON_AddObjectToObject(cJSON_AddObjectToObject(b, "action"), "event");
        cJSON_AddStringToObject(act, "name", event);
        auto *txt = node(label, "Text", nullptr);
        if (cell >= 0) {
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(act, "context"), "cell", cell);
            cJSON_AddStringToObject(cJSON_AddObjectToObject(txt, "text"), "@path", ("/" + id).c_str());
        } else
            cJSON_AddStringToObject(txt, "text", caption);
    };
    for (int y = 0; y < 4; ++y) {
        auto id = "row" + std::to_string(y);
        add(children, id);
        auto *row = cJSON_AddArrayToObject(node(id, "Row", nullptr), "children");
        for (int x = 0; x < 4; ++x) {
            int i = y * 4 + x;
            button(row, "c" + std::to_string(i), nullptr, "open", i);
        }
    }
    add(children, "status");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(node("status", "Text", "body"), "text"), "@path",
                            "/status");
    add(children, "tools");
    auto *tools = cJSON_AddArrayToObject(node("tools", "Row", nullptr), "children");
    button(tools, "mode", "翻格/标旗", "mode", -1);
    button(tools, "reset", "重玩", "reset", -1);
    cJSON_AddItemToObject(surface, "dataModel", cJSON_Parse(boardData().c_str()));
    auto json = printJson(msg);
    cJSON_Delete(msg);
    return json;
}
bool GeneratedPage::handleGame(const char *name, int cell) {
    if (!gameActive_)
        return false;
    if (!strcmp(name, "open"))
        game_.select(cell);
    else if (!strcmp(name, "mode"))
        game_.toggleMode();
    else if (!strcmp(name, "reset"))
        game_.reset(esp_random(), mines_);
    else
        return false;
    std::string patch =
        R"({"version":"1.0","updateDataModel":{"surfaceId":"mine","value":)" + boardData() + "}}";
    char error[96]{};
    return lvp_a2ui_receive(session_, patch.data(), patch.size(), error, sizeof(error)) == LVP_OK;
}
