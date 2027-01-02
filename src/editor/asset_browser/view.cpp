#include <SDL3/SDL.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <set>

#include "editor/asset_browser/view_internal.hh"
#include "editor/asset_browser_view.hh"
#include "editor/document.hh"
#include "editor/project.hh"
#include "gl.h"
#include "texture.hh"
#include "ui/icons.h"
#include "ui/texture_image.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
using editor::AssetEntry;
using editor::AssetType;
namespace fs = std::filesystem;
using namespace assetview::detail;

// --- layout ---

ImRect AssetBrowser::dock(ImRect area, float& height) {
    if (open) return ui::bottomDock(area, height, &m_rect);
    m_rect = ImRect(ImVec2(area.Min.x, area.Max.y - kHeaderH), area.Max);
    return ImRect(area.Min, ImVec2(area.Max.x, m_rect.Min.y - size::gutter));
}

std::vector<AssetBrowser::Request> AssetBrowser::takeRequests() {
    std::vector<Request> r;
    r.swap(m_requests);
    return r;
}

const AssetEntry* AssetBrowser::dragging() const {
    // Folders only move inside the panel; outside it, files are what drag.
    const AssetEntry* e = m_dragging ? m_index.find(m_pressed) : nullptr;
    return e && e->type != AssetType::Folder ? e : nullptr;
}

bool AssetBrowser::hasKeyboard() const { return m_searching || !m_renaming.empty(); }

std::string AssetBrowser::shownList() const {
    std::string s;
    for (const std::string& p : m_shown) s += (s.empty() ? "" : "|") + baseName(p);
    return s;
}

// --- drawing ---

void AssetBrowser::draw(ImDrawList* dl, editor::Document& doc) {
    ImGuiIO& io = ImGui::GetIO();
    m_thumbLoads = 0;
    const double now = ImGui::GetTime();
    const bool otherProject = doc.projectRoot() != m_index.project();
    if (otherProject || m_scannedAt < 0 || now - m_scannedAt >= 1.0) {
        m_scannedAt = now;
        if (otherProject) {
            m_folder.clear();
            m_selected.clear();
            m_query.clear();
            m_collapsed.clear();
            m_scroll = m_treeScroll = 0;
            dropThumbnails();
            // A project just opened has no undo step that could bring old
            // deletes back: what has lain in its trash for a month goes.
            if (int n = editor::emptyOldTrash(doc.projectRoot(), fs::file_time_type::clock::now()))
                notice("Emptied " + std::to_string(n) + (n == 1 ? " delete" : " deletes") +
                           " older than 30 days from the project's .trash",
                       false);
        }
        if (m_index.scan(doc.projectRoot())) {
            if (!m_folder.empty() && !m_index.find(m_folder)) m_folder.clear();
            if (!m_selected.empty() && !m_index.find(m_selected)) m_selected.clear();
        }
    }
    {
        fs::path rel = doc.scenePath().lexically_relative(doc.projectRoot());
        std::u8string u = rel.generic_u8string();
        m_openScene = doc.projectRoot().empty() ? std::string() : std::string(u.begin(), u.end());
    }
    m_refs.update(m_index, doc.scene(), m_openScene, doc.revision());
    m_folderTargets.clear();
    if (!m_reveal.empty()) {
        const AssetEntry* e = m_index.find(m_reveal);
        const size_t slash = m_reveal.rfind('/');
        m_folder = e ? e->folder : slash == std::string::npos ? std::string() : m_reveal.substr(0, slash);
        if (!m_folder.empty() && !m_index.find(m_folder)) m_folder.clear();
        m_query.clear();
        m_types = 0;
        for (std::string a = m_folder; !a.empty();) {
            m_collapsed[a] = false;
            const size_t s = a.rfind('/');
            a = s == std::string::npos ? std::string() : a.substr(0, s);
        }
        m_selected = e ? m_reveal : std::string();
        m_scrollToSelected = e != nullptr;
        m_reveal.clear();
    }

    const ImRect r = m_rect;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (r.Contains(io.MousePos))
            m_focused = true;
        else if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
            m_focused = false;
    }
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    dl->AddRect(r.Min, r.Max, m_focused && open ? withAlpha(color::accent, 90) : rgb(0xffffff, 8), radius::window);
    ImGui::PushID("assetbrowser");
    header(dl, ImRect(r.Min, ImVec2(r.Max.x, r.Min.y + kHeaderH)));
    if (open) {
        const ImRect body(ImVec2(r.Min.x, r.Min.y + kHeaderH), r.Max);
        dl->AddLine(ImVec2(body.Min.x, body.Min.y), ImVec2(body.Max.x, body.Min.y), color::border);
        if (doc.projectRoot().empty()) {
            Fonts& f = fonts();
            textCentered(dl, body, f.regular, type::body, color::textFaint,
                         "Open or create a project to see its files here.");
            m_shown.clear();
        } else {
            const ImRect tree(body.Min + ImVec2(0, 1), ImVec2(body.Min.x + kTreeW, body.Max.y));
            folderTree(dl, tree);
            dl->AddLine(ImVec2(tree.Max.x, tree.Min.y), ImVec2(tree.Max.x, tree.Max.y), color::border);
            const ImRect area(ImVec2(tree.Max.x + 1, body.Min.y + 1), ImVec2(body.Max.x, body.Max.y - kFooterH));
            files(dl, area, doc);
            footer(dl, ImRect(ImVec2(area.Min.x, area.Max.y), body.Max));
        }
        // Keys while the panel has the keyboard.
        const AssetEntry* sel = m_index.find(m_selected);
        if (m_focused && sel && !hasKeyboard() && !io.WantTextInput &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
                m_menuFor = m_selected;
                if (!sel->madeBy.empty() || holdsOpenScene(*sel)) {
                    m_ask = Ask::CannotRename;
                    m_askFor = m_selected;
                    m_openAsk = true;
                } else {
                    m_renaming = m_selected;
                    m_renameStart = true;
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                m_askFor = m_selected;
                m_ask =
                    m_refs.to(m_index, m_selected).empty() && !holdsOpenScene(*sel) ? Ask::Delete : Ask::CannotDelete;
                m_openAsk = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
                openEntry(*sel);
        }
    }
    menu(doc);
    prompt(doc);
    ImGui::PopID();

    // Drag out: past the threshold the asset follows the pointer; released
    // outside the panel it goes to the main screen.
    // Released on a folder in the panel (a tree row or a tile), a file or
    // folder moves there.
    std::string dropFolder;
    if (!m_pressed.empty() && m_dragging && r.Contains(io.MousePos))
        for (const auto& [fr, folder] : m_folderTargets)
            if (fr.Contains(io.MousePos)) {
                const bool self = folder == m_pressed || folder.rfind(m_pressed + "/", 0) == 0;
                if (!self && folder != parentOfPath(m_pressed)) {
                    dropFolder = folder;
                    ImGui::GetForegroundDrawList()->AddRect(fr.Min, fr.Max, color::accent, radius::field, 0, 2.0f);
                }
                break;
            }
    if (!m_pressed.empty()) {
        const AssetEntry* e = m_index.find(m_pressed);
        if (!e) {
            m_pressed.clear();
            m_dragging = false;
        } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (!m_dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6)) m_dragging = true;
        } else {
            if (m_dragging && !dropFolder.empty()) {
                const std::string moving = m_pressed;
                m_pressed.clear();
                m_dragging = false;
                moveInto(doc, moving, dropFolder);
            } else if (m_dragging && !r.Contains(io.MousePos) && e->type != AssetType::Folder) {
                m_requests.push_back({Request::Drop, e->path, e->type, io.MousePos, {}, {}, false});
                m_focused = false;  // the keyboard goes with the file
            }
            m_pressed.clear();
            m_dragging = false;
        }
    }
    if (const AssetEntry* e = m_dragging ? m_index.find(m_pressed) : nullptr) {
        Fonts& f = fonts();
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const ImVec2 at = io.MousePos + ImVec2(14, 10);
        const ImVec2 ts = measure(f.medium, type::body, e->name.c_str());
        ImRect tag(at, at + ImVec2(ts.x + 40, 28));
        fg->AddRectFilled(tag.Min, tag.Max, color::raised, radius::field);
        fg->AddRect(tag.Min, tag.Max, color::borderStrong, radius::field);
        text(fg, ImVec2(tag.Min.x + space::sm, centerY(f.medium, type::icon, tag.Min.y, tag.Max.y)), f.medium,
             type::icon - 1, typeColor(e->type), typeIcon(e->type));
        text(fg, ImVec2(tag.Min.x + 30, centerY(f.medium, type::body, tag.Min.y, tag.Max.y)), f.medium, type::body,
             color::text, e->name.c_str());
    }
}

// --- actions ---

void AssetBrowser::reveal(const std::string& path) {
    m_reveal = path;
    open = true;
}

void AssetBrowser::openEntry(const AssetEntry& e) {
    if (e.type == AssetType::Folder) {
        m_folder = e.path;
        m_query.clear();
        m_types = 0;
        m_scroll = 0;
        for (std::string a = e.path; !a.empty();) {
            const size_t s = a.rfind('/');
            a = s == std::string::npos ? std::string() : a.substr(0, s);
            m_collapsed[a] = false;
        }
        return;
    }
    m_requests.push_back({Request::Open, e.path, e.type, {}, {}, {}, false});
}

void AssetBrowser::after(editor::Document& doc, const editor::AssetOp& op, const std::string& done) {
    if (!op.error.empty()) {
        notice(op.error, true);
        return;
    }
    m_index.scan(m_index.project());
    m_scannedAt = ImGui::GetTime();
    m_refs.update(m_index, doc.scene(), m_openScene, doc.revision());
    // Files the document may have looked for, under either name.
    std::vector<std::string> recheck;
    for (const std::string& p : op.touched) {
        const AssetType t = editor::classifyAsset(fs::path(p));
        if (t == AssetType::Mesh || t == AssetType::Texture || t == AssetType::Script || t == AssetType::Audio ||
            t == AssetType::Animation)
            recheck.push_back(p);
        m_thumbs.erase(p);
    }
    if (!recheck.empty()) doc.refreshAssets(recheck);
    if (!done.empty()) notice(done, false);
}

editor::AssetOp AssetBrowser::convertBlocks(editor::Document& doc, const std::string& path) {
    m_index.scan(m_index.project());  // a blocks script saved a moment ago is listed
    m_scannedAt = ImGui::GetTime();
    const editor::AssetOp op = editor::convertBlocksToLua(doc, m_index, m_openScene, path);
    after(doc, op, {});
    return op;
}

void AssetBrowser::moveInto(editor::Document& doc, const std::string& asset, const std::string& folder) {
    const std::string name = baseName(asset);
    editor::AssetOp op = editor::applyAssetPlan(doc, m_index, m_openScene,
                                                editor::planMove(m_index, m_refs, asset, folder, m_openScene));
    if (!op.error.empty()) op.error = "Could not move " + name + ": " + op.error;
    if (op.error.empty() && op.touched.empty()) return;  // already there
    after(doc, op,
          "Moved " + name + " to " + (folder.empty() ? projectName(m_index.project()) : folder) + updatedNote(op));
    if (op.error.empty()) {
        if (m_folder == asset || m_folder.rfind(asset + "/", 0) == 0)
            m_folder = op.path + m_folder.substr(asset.size());
        m_selected = op.path;
    }
}

bool AssetBrowser::holdsOpenScene(const AssetEntry& e) const {
    return !m_openScene.empty() &&
           (e.path == m_openScene || (e.type == AssetType::Folder && m_openScene.rfind(e.path + "/", 0) == 0));
}

void AssetBrowser::commitRename(editor::Document& doc, const std::string& typed) {
    const AssetEntry* e = m_index.find(m_renaming);
    if (!e) return;
    const std::string old = e->name;
    if (typed == stemOf(*e) || typed == e->name) return;
    editor::AssetOp op = editor::applyAssetPlan(doc, m_index, m_openScene,
                                                editor::planRename(m_index, m_refs, m_renaming, typed, m_openScene));
    if (!op.error.empty()) op.error = "Could not rename " + old + ": " + op.error;
    after(doc, op, "Renamed " + old + " to " + baseName(op.path) + updatedNote(op));
    if (op.error.empty()) {
        if (m_folder == m_renaming) m_folder = op.path;
        m_selected = op.path;
    }
}
// --- thumbnails ---

unsigned AssetBrowser::thumbnail(const AssetEntry& e, int* w, int* h) {
    Thumb& t = m_thumbs[e.path];
    if ((t.tex || t.failed) && (t.mtime != e.mtime || t.settingsTime != e.settingsTime)) {
        if (t.tex) glDeleteTextures(1, &t.tex);
        t = Thumb{};
    }
    if (!t.tex && !t.failed && m_thumbLoads < 4) {
        ++m_thumbLoads;
        t.mtime = e.mtime;
        t.settingsTime = e.settingsTime;
        int n = 0;
        const fs::path file = absPath(m_index.project(), e.path);
        std::u8string u = file.u8string();
        // Top row first, the way the file stores it: ImGui draws with v down.
        stbi_set_flip_vertically_on_load_thread(0);
        unsigned char* px = stbi_load(std::string(u.begin(), u.end()).c_str(), &t.w, &t.h, &n, 4);
        if (px) {
            try {
                splash::applyTextureSettings(splash::loadTextureSettings(file), px, size_t(t.w) * t.h);
            } catch (const std::exception&) {
                // The image as it is: the inspector and the export say what is wrong with the file.
            }
        }
        if (!px) {
            t.failed = true;
        } else {
            GLuint id = 0;
            glGenTextures(1, &id);
            glBindTexture(GL_TEXTURE_2D, id);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t.w, t.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            // PS1 art: nearest, so a 64 px texture stays crisp at thumbnail size.
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            stbi_image_free(px);
            t.tex = id;
        }
    }
    *w = t.w;
    *h = t.h;
    return t.tex;
}

void AssetBrowser::dropThumbnails() {
    for (auto& [p, t] : m_thumbs)
        if (t.tex) glDeleteTextures(1, &t.tex);
    m_thumbs.clear();
}

}  // namespace ui
