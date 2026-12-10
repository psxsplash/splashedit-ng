#include "editor/asset_browser_view.hh"

#include <SDL3/SDL.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <set>

#include "editor/document.hh"
#include "editor/project.hh"
#include "gl.h"
#include "ui/icons.h"
#include "ui/texture_image.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "editor/asset_browser/view_internal.hh"

namespace ui {

using namespace theme;
using editor::AssetEntry;
using editor::AssetType;
namespace fs = std::filesystem;
using namespace assetview::detail;

void AssetBrowser::menu(editor::Document& doc) {
    static const char* id = "##assetmenu";
    if (m_openMenu) {
        m_openMenu = false;
        ImGui::OpenPopup(id);
    }
    if (!ImGui::IsPopupOpen(id)) return;
    const AssetEntry* e = m_menuFor.empty() ? nullptr : m_index.find(m_menuFor);
    const fs::path project = m_index.project();
    std::vector<MenuItem> items;
    if (e) {
        const std::string path = e->path;
        const AssetType t = e->type;
        const std::vector<editor::AssetRef> refs = m_refs.to(m_index, path);
        const char* openLabel = t == AssetType::Folder   ? "Open"
                                : t == AssetType::Script ? "Edit script"
                                : t == AssetType::Scene  ? "Open scene"
                                : t == AssetType::Prefab ? "Open prefab"
                                : t == AssetType::Model || t == AssetType::Mesh ? "Add to scene"
                                                                                : "Open in default app";
        items.push_back({openLabel, "Enter", t != AssetType::Scene || path != m_openScene, [this, path] {
                             if (const AssetEntry* x = m_index.find(path)) openEntry(*x);
                         }});
        const editor::AssetRef* inScene = nullptr;
        for (const editor::AssetRef& r : refs)
            if (r.scene == m_openScene && !r.path.empty()) {
                inScene = &r;
                break;
            }
        if (t != AssetType::Folder) {
            std::vector<int> obj = inScene ? inScene->path : std::vector<int>{};
            items.push_back({"Find in scene", "", inScene != nullptr,
                             [this, obj] { m_requests.push_back({Request::Select, {}, {}, {}, obj, {}, false}); }});
        }
        std::error_code ec;
        if (t == AssetType::Model && e->folder == "models" && fs::exists(absPath(project, path + ".import.json"), ec))
            items.push_back({"Reimport", "", true, [this, path] { m_requests.push_back({Request::Reimport, path, AssetType::Model, {}, {}, {}, false}); }});
        items.push_back({});
        const bool generated = !e->madeBy.empty();
        const bool holdsOpen = holdsOpenScene(*e);
        const std::string holder = e->folder;
        items.push_back({"Rename", "F2", true, [this, path, holder, generated, holdsOpen] {
                             if (generated || holdsOpen) {
                                 m_ask = Ask::CannotRename;
                                 m_askFor = path;
                                 m_openAsk = true;
                             } else {
                                 // Renamed in place in the grid: from the tree, show the folder holding it.
                                 if (std::find(m_shown.begin(), m_shown.end(), path) == m_shown.end()) {
                                     m_folder = holder;
                                     m_query.clear();
                                     m_types = 0;
                                     m_scroll = 0;
                                 }
                                 m_selected = path;
                                 m_renaming = path;
                                 m_renameStart = true;
                             }
                         }});
        items.push_back({"Delete", "Del", true, [this, path, refs, holdsOpen] {
                             m_askFor = path;
                             m_ask = refs.empty() && !holdsOpen ? Ask::Delete : Ask::CannotDelete;
                             m_openAsk = true;
                         }});
        items.push_back({});
        const std::string folder = e->folder;
        items.push_back({"Reveal in file manager", "", true, [project, folder] {
                             SDL_OpenURL(editor::fileUrl(absPath(project, folder)).c_str());
                         }});
        items.push_back({"Copy path", "", true, [path] { SDL_SetClipboardText(path.c_str()); }});
    } else {
        // The grid's folder, or the root's from the tree: what is made there shows in the grid.
        const std::string folder = m_menuIn;
        items.push_back({"New folder", "", m_query.empty() && !m_types, [this, &doc, project, folder] {
                             std::string name = "New Folder";
                             std::error_code ec;
                             for (int n = 2; fs::exists(absPath(project, folder.empty() ? name : folder + "/" + name), ec); ++n)
                                 name = "New Folder " + std::to_string(n);
                             const std::string rel = folder.empty() ? name : folder + "/" + name;
                             fs::create_directory(absPath(project, rel), ec);
                             if (ec) {
                                 notice("Could not create " + rel + ": " + ec.message(), true);
                                 return;
                             }
                             m_index.scan(project);
                             m_refs.update(m_index, doc.scene(), m_openScene, doc.revision());
                             m_folder = folder;
                             m_selected = rel;
                             m_renaming = rel;
                             m_renameStart = true;
                         }});
        // A script here, with the starter an object's script gets, renamed straight away.
        auto newScript = [this, &doc, project, folder](editor::ScriptLanguage lang) {
            const std::string text = lang == editor::ScriptLanguage::Blocks
                                         ? editor::blocksTemplate(editor::ScriptKind::Object)
                                         : editor::scriptTemplate("New Script", editor::ScriptKind::Object);
            const editor::NewScript ns = editor::writeNewScript(project, folder, "new_script", lang, text);
            if (!ns.error.empty()) {
                notice("Could not create a script: " + ns.error, true);
                return;
            }
            m_index.scan(project);
            m_refs.update(m_index, doc.scene(), m_openScene, doc.revision());
            m_folder = folder;
            m_selected = ns.path;
            m_renaming = ns.path;
            m_renameStart = true;
        };
        items.push_back({"New blocks script", "", m_query.empty() && !m_types,
                         [newScript] { newScript(editor::ScriptLanguage::Blocks); }});
        items.push_back({"New Lua script", "", m_query.empty() && !m_types,
                         [newScript] { newScript(editor::ScriptLanguage::Lua); }});
        items.push_back({"Reveal in file manager", "", true, [project, folder] {
                             SDL_OpenURL(editor::fileUrl(absPath(project, folder)).c_str());
                         }});
        items.push_back({"Refresh", "", true, [this] { m_scannedAt = -1; }});
    }
    float w, h;
    menuSize(items, &w, &h);
    placeMenu(m_menuPos, m_menuPos, w, &h);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    const bool shown = ImGui::BeginPopup(id, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!shown) return;
    std::function<void()> run = menuRows(items, w, h, "assets.menu");
    if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (run) run();
}

// Delete's confirmation, or why a rename or delete is refused, with what uses the file.
void AssetBrowser::prompt(editor::Document& doc) {
    static const char* id = "##assetprompt";
    if (m_openAsk) {
        m_openAsk = false;
        ImGui::OpenPopup(id);
    }
    if (m_ask == Ask::None) return;
    const AssetEntry* e = m_index.find(m_askFor);
    const float w = 460;
    ImVec2 d = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(d.x * 0.5f, d.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    const bool shown = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (!shown) {
        m_ask = Ask::None;
        return;
    }
    if (!e) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        m_ask = Ask::None;
        return;
    }
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    const std::vector<editor::AssetRef> refs = m_refs.to(m_index, e->path);
    std::vector<std::string> lines;
    std::string title, body;
    if (m_ask == Ask::Delete) {
        title = "Delete " + e->name + "?";
        const std::vector<std::string> set = editor::deletionSet(m_index, e->path);
        body = std::string(set.size() > 1 ? "These files go" : "The file goes") +
               " to the project's .trash folder. Undo (Ctrl+Z) brings " + (set.size() > 1 ? "them" : "it") + " back.";
        if (set.size() > 1)
            for (const std::string& p : set) lines.push_back(p);
    } else {
        title = "Cannot " + std::string(m_ask == Ask::CannotRename ? "rename " : "delete ") + e->name;
        if (holdsOpenScene(*e)) {
            body = std::string(e->type == AssetType::Folder ? "It holds the open scene" : "It is the open scene") +
                   (m_ask == Ask::CannotRename ? ", whose file the editor keeps open. Use Save As to give the scene another name."
                                               : ", whose file the editor keeps open. Open another scene first.");
        } else if (!e->madeBy.empty() && m_ask == Ask::CannotRename) {
            body = "The import of " + e->madeBy + " wrote it and writes it again on every import. Rename the model instead.";
        } else {
            body = std::string("Deleting it would break ") +
                   (refs.size() == 1 ? "this reference" : "these references") + ". Point " + (refs.size() == 1 ? "it" : "them") +
                   " at another file first.";
            for (const editor::AssetRef& r : refs)
                lines.push_back((r.object.empty() ? std::string("Scene settings") : r.object) + "  \xc2\xb7  " + r.field + "  \xc2\xb7  " + r.scene);
        }
    }
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, fit(f.semibold, type::title, title, inner).c_str());
    y += 26;
    // The body wraps at the prompt's width.
    {
        std::string line, word;
        auto flush = [&]() {
            text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, line.c_str());
            y += 18;
            line.clear();
        };
        for (size_t i = 0; i <= body.size(); ++i) {
            if (i == body.size() || body[i] == ' ') {
                const std::string next = line.empty() ? word : line + " " + word;
                if (!line.empty() && measure(f.regular, type::label, next.c_str()).x > inner) {
                    flush();
                    line = word;
                } else {
                    line = next;
                }
                word.clear();
            } else {
                word += body[i];
            }
        }
        if (!line.empty()) flush();
    }
    if (!lines.empty()) {
        y += space::xs;
        const size_t maxLines = 6;
        const float boxH = static_cast<float>(std::min(lines.size(), maxLines + (lines.size() > maxLines ? 1 : 0))) * 20.0f + space::sm * 2;
        dl->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + inner, y + boxH), color::field, radius::field);
        float ly = y + space::sm;
        for (size_t i = 0; i < lines.size() && i < maxLines; ++i, ly += 20)
            text(dl, ImVec2(o.x + space::sm, ly), f.regular, type::label, color::text, fit(f.regular, type::label, lines[i], inner - space::md).c_str());
        if (lines.size() > maxLines)
            text(dl, ImVec2(o.x + space::sm, ly), f.regular, type::label, color::textFaint,
                 ("and " + std::to_string(lines.size() - maxLines) + " more").c_str());
        y += boxH;
    }
    y += space::lg;
    auto width = [&](const char* l) { return space::md * 2 + measure(f.medium, type::body, l).x; };
    int done = 0;  // 1 confirm, 2 cancel, 3 show in scene
    float bx = o.x + inner;
    if (m_ask == Ask::Delete) {
        bx -= width("Delete");
        if (button("delete", ImVec2(bx, y), nullptr, "Delete", ButtonKind::Primary) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) done = 1;
        if (button("cancel", ImVec2(o.x, y), nullptr, "Cancel", ButtonKind::Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) done = 2;
    } else {
        bx -= width("OK");
        if (button("ok", ImVec2(bx, y), nullptr, "OK", ButtonKind::Primary) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            done = 2;
        const editor::AssetRef* inScene = nullptr;
        for (const editor::AssetRef& r : refs)
            if (r.scene == m_openScene && !r.path.empty()) {
                inScene = &r;
                break;
            }
        if (inScene && button("show", ImVec2(o.x, y), nullptr, "Show in scene", ButtonKind::Secondary)) {
            m_requests.push_back({Request::Select, {}, {}, {}, inScene->path, {}, false});
            done = 3;
        }
    }
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    if (done) {
        ImGui::CloseCurrentPopup();
        if (done == 1) {
            const std::string name = e->name;
            editor::AssetOp op = editor::applyAssetPlan(doc, m_index, m_openScene, editor::planDelete(m_index, m_refs, e->path, m_openScene));
            if (!op.error.empty()) op.error = "Could not delete " + name + ": " + op.error;
            after(doc, op, "Moved " + name + " to the project's .trash folder (Ctrl+Z brings it back)");
            if (op.error.empty()) m_selected.clear();
        }
        m_ask = Ask::None;
    }
    ImGui::EndPopup();
}

}  // namespace ui
