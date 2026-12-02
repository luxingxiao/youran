#pragma once
#include "lvglplus_a2ui.h"
#include "minefield.hpp"
#include "reply_card.hpp"
#include <memory>
#include <string>

// Owned by the XML worker until take(), then exclusively by the LVGL task.
class GeneratedPage {
  public:
    ~GeneratedPage();
    static bool request(std::string envelope, ReplyCard fallback, int width, int height, bool expectApp = false);
    static void cancel();
    static std::unique_ptr<GeneratedPage> take();
    static void registerAssets();
    bool compile(std::string envelope, int width, int height, bool expectApp = false);
    void stylePages(lvp_ui *view) const;
    bool handleGame(const char *name, int cell);
    lvp_context *context = nullptr;
    ReplyCard fallback;
    bool usedFallback = false, application = false;
    std::string envelope, action, validationError;

  private:
    lvp_a2ui *session_ = nullptr;
    lvp_source *native_ = nullptr;
    Minefield game_;
    bool gameActive_ = false;
    int mines_ = 3;
    std::string gameLayout_;
    static lvp_source *loadCompiled(void *user, const char *manifest, const char *xml, const char *model,
                                    char *error, size_t size);
    std::string boardEnvelope(const char *title);
    std::string boardData() const;
};
