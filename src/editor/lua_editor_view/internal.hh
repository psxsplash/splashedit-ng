#pragma once

// Helpers shared by the script editor view files. Not part of the public API.

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "editor/blocks_view.hh"
#include "editor/lua_editor.hh"
#include "editor/lua_editor_view.hh"
#include "ui/theme.h"

namespace ui {

namespace lua = editor::lua;

struct ScriptTabs::Tab {
    lua::Script script;
    ImVec2 scroll{0, 0};
    bool focused = false;
    bool reveal = false, revealCenter = false;  // scroll the cursor into view
    double lastInput = 0;                       // the caret blink restarts on input
    double lastEdit = 0;                        // the compile check waits for a pause
    uint64_t seenRevision = 0;
    // Completion.
    bool compOpen = false, compForced = false;
    lua::Completions comp;
    int compSel = 0, compTop = 0;
    uint64_t compRevision = 0;
    lua::Pos compCursor;
    ImRect compRect;
    // Find and replace.
    bool findOpen = false, findFocus = false;
    lua::FindOptions opts;  // inSelection searches the buffer's find scope
    bool replaceOpen = false, replaceFocus = false;
    bool findEditing = false, replaceEditing = false;  // last frame
    std::string query, searched, replacement;
    ImRect findRect;
    // The file changed on disk under unsaved edits: Reload or Keep mine.
    bool diskChanged = false;
    // The file was deleted on disk: Save writes it again, or Close.
    bool diskDeleted = false;
    bool closeAsked = false;  // Close on that bar, done by the next tabStrip
    // API docs shown by go-to-definition on an API name, until the cursor moves.
    const lua::ApiSymbol* peek = nullptr;
    lua::Pos peekAt;
    // Caches, by revision and position.
    uint64_t callRevision = 0;
    lua::Pos callPos{-1, -1};
    lua::Lookup call;
    uint64_t hoverRevision = 0;
    lua::Pos hoverPos{-1, -1};
    lua::Lookup hover;
    double hoverSince = 0;
    int flashLine = -1;  // after go-to-definition
    double flashAt = 0;
    // A .blocks file: the block editor shows it. The buffer keeps the file's
    // text (saving, the dirty mark and changes on disk work as for Lua); each
    // block edit, undo and redo is one buffer edit, so the buffer's undo
    // steps keep pace with the block editor's.
    std::unique_ptr<BlocksView> blocks;
    uint64_t blocksRev = 0;     // the buffer revision the block editor shows
    bool blocksSynced = false;  // false: the next sync starts its undo over
    // The chunk name breakpoints use for this file, for `chunkFor` in `chunkProject`.
    std::string chunk;
    std::filesystem::path chunkFor, chunkProject;
    bool gutterPress = false;  // the left button went down in the gutter
};

namespace lua_view {

void syncBlocks(ScriptTabs::Tab& t);
void replaceAll(lua::Buffer& b, const std::string& text);
void applyBlocks(ScriptTabs::Tab& t, const BlocksView::Result& res);
void saveTab(ScriptTabs& tabs, ScriptTabs::Tab& t, std::vector<std::filesystem::path>* saved);

ImU32 tokColor(lua::Tok k);
extern ImRect g_cardBounds;
ImRect infoCard(ImVec2 at, bool above, const std::string& sig, const std::string& doc, int arg = -1,
                const ImRect* beside = nullptr);
std::string signatureOf(const lua::Lookup& l);
std::string docOf(const lua::Lookup& l);
void squiggle(ImDrawList* dl, float x0, float x1, float y, ImU32 col);
// `scene`: the open scene's names, for TimelineEvents. and TriggerBoxes.
void openCompletion(ScriptTabs::Tab& t, bool forced, const BlocksView::Context& scene);
void acceptCompletion(ScriptTabs::Tab& t);
void gotoDefinition(ScriptTabs::Tab& t, lua::Pos p, double now);
const char* kindBadge(lua::ItemKind k, ImU32* col);
void drawFindBar(ImDrawList* dl, ImGuiIO& io, ScriptTabs::Tab& t, lua::Buffer& b, theme::Fonts& f, const ImRect& body,
                 const ImRect& area, const std::vector<std::pair<lua::Pos, lua::Pos>>& found, std::string& notice,
                 bool& noticeBad);
void drawStatusLine(ImDrawList* dl, theme::Fonts& f, ScriptTabs::Tab& t, lua::Buffer& b, const ImRect& status,
                    const lua::Diagnostic& diag, const lua::Pos& cur);

}  // namespace lua_view

}  // namespace ui
