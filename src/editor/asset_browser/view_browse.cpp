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
#include "ui/icons.h"
#include "ui/sound_preview.hh"
#include "ui/texture_image.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
using editor::AssetEntry;
using editor::AssetType;
namespace fs = std::filesystem;
using namespace assetview::detail;

void AssetBrowser::header(ImDrawList* dl, ImRect h) {
    Fonts& f = fonts();
    // The dock's tab strip: the main screen's (Project and Timeline) when
    // set, else Project alone.
    ImRect tr;
    if (tabs) {
        tr = ImRect(h.Min, ImVec2(h.Min.x + tabsWidth, h.Max.y));
        tabs(dl, tr);
    } else {
        const char* tab = "Project";
        const float tw = measure(f.semibold, type::body, tab).x + 30 + space::md * 2;
        tr = ImRect(h.Min, ImVec2(h.Min.x + tw, h.Max.y));
        if (interact("tab", tr).clicked && !windowed) open = !open;
        text(dl, ImVec2(tr.Min.x + space::md, centerY(f.medium, type::icon, tr.Min.y, tr.Max.y)), f.medium,
             type::icon - 1, typeColor(AssetType::Folder), icon::folderOpen);
        text(dl, ImVec2(tr.Min.x + space::md + 22, centerY(f.semibold, type::body, tr.Min.y, tr.Max.y)), f.semibold,
             type::body, color::text, tab);
        if (open)
            dl->AddRectFilled(ImVec2(tr.Min.x + space::sm, tr.Max.y - 2), ImVec2(tr.Max.x - space::sm, tr.Max.y),
                              color::accent, 1);
    }
    // The tabs take the strip's full height (the Timeline's header's, so the
    // strip does not jump between tabs); the controls keep a 34 px band
    // across its middle.
    h = ImRect(ImVec2(h.Min.x, h.GetCenter().y - 17), ImVec2(h.Max.x, h.GetCenter().y + 17));

    // Right: collapse, view mode, type filter, search.
    float x = h.Max.x - space::xs;
    // The chevron points the way the panel goes: down to fold it, up (where
    // it opens, from the bottom of the window) to show it.
    if (!windowed) {
        ImRect cb(ImVec2(x - 26, h.Min.y + 4), ImVec2(x, h.Max.y - 4));
        nameRect("project.collapse", cb);
        if (iconButton("collapse", cb, open ? icon::chevronDown : icon::chevronUp, false,
                       open ? "Hide the Project panel" : "Show the Project panel"))
            open = !open;
        x = cb.Min.x - space::xs;
    }
    if (!open) return;
    ImRect lb(ImVec2(x - 26, h.Min.y + 4), ImVec2(x, h.Max.y - 4));
    if (iconButton("listview", lb, kList, m_list, "List")) m_list = true;
    ImRect gb(ImVec2(lb.Min.x - 28, h.Min.y + 4), ImVec2(lb.Min.x - 2, h.Max.y - 4));
    if (iconButton("gridview", gb, kLayoutGrid, !m_list, "Grid")) m_list = false;
    x = gb.Min.x - space::sm;
    static const char* typeNames[] = {"All types",  "Models", "Meshes",  "Textures", "Scripts",    "Audio",
                                      "Animations", "Scenes", "Prefabs", "Fonts",    "Other files"};
    static const AssetType typeOf[] = {AssetType::Folder, AssetType::Model, AssetType::Mesh,      AssetType::Texture,
                                       AssetType::Script, AssetType::Audio, AssetType::Animation, AssetType::Scene,
                                       AssetType::Prefab, AssetType::Font,  AssetType::Other};
    static_assert(sizeof typeOf / sizeof typeOf[0] == editor::kAssetTypes, "a filter entry per asset type");
    int current = 0;
    for (int i = 1; i < editor::kAssetTypes; ++i)
        if (m_types == (1u << static_cast<unsigned>(typeOf[i]))) current = i;
    ImRect tf(ImVec2(x - 132, h.Min.y + 5), ImVec2(x, h.Max.y - 5));
    dropdown("typefilter", tf, nullptr, typeNames[current]);
    nameRect("project.typefilter", tf);  // scripted tests
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup("##typefilter");
    if (ImGui::IsPopupOpen("##typefilter")) {
        std::vector<MenuItem> items;
        for (int i = 0; i < editor::kAssetTypes; ++i)
            items.push_back({std::string(i == current ? "\xe2\x80\xa2 " : "") + typeNames[i], "", true, [this, i] {
                                 m_types = i == 0 ? 0 : 1u << static_cast<unsigned>(typeOf[i]);
                                 m_scroll = 0;
                             }});
        float mw, mh;
        menuSize(items, &mw, &mh);
        mw = std::max(mw, tf.GetWidth());
        // Under the field, its right edge on the field's; above it when there
        // is no room below (the docked panel sits at the bottom of the
        // window), and no taller than the window, its rows scrolling.
        placeMenu(ImVec2(tf.Max.x - mw, tf.Max.y + space::xs), ImVec2(tf.Max.x, tf.Min.y - space::xs), mw, &mh);
        const bool shown = beginMenuPopup("##typefilter");
        if (shown) {
            std::function<void()> run = menuRows(items, mw, mh, "project.types");
            if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if (run) run();
        }
    }
    x = tf.Min.x - space::sm;
    const float sw = std::clamp(x - tr.Max.x - 220, 120.0f, 240.0f);
    ImRect sr(ImVec2(x - sw, h.Min.y + 5), ImVec2(x, h.Max.y - 5));
    const std::string before = m_query;
    m_searching = searchField("search", sr, "Search files", nullptr, &m_query, false);
    if (m_query != before) m_scroll = 0;

    // Breadcrumb: the project, then each folder down to the one shown.
    float bx = tr.Max.x + space::sm;
    const float bmax = sr.Min.x - space::sm;
    std::vector<std::pair<std::string, std::string>> crumbs{{"", projectName(m_index.project())}};
    if (!m_query.empty() || m_types) {
        crumbs.push_back({m_folder, m_query.empty() ? "Filtered" : "Search"});
    } else {
        std::string acc;
        size_t start = 0;
        while (start < m_folder.size()) {
            size_t slash = m_folder.find('/', start);
            if (slash == std::string::npos) slash = m_folder.size();
            acc = m_folder.substr(0, slash);
            crumbs.push_back({acc, m_folder.substr(start, slash - start)});
            start = slash + 1;
        }
    }
    for (size_t i = 0; i < crumbs.size() && bx < bmax; ++i) {
        if (i) {
            text(dl, ImVec2(bx, centerY(f.medium, type::label, h.Min.y, h.Max.y)), f.medium, type::label,
                 color::textFaint, icon::chevronRight);
            bx += 16;
        }
        const std::string label = fit(f.regular, type::body, crumbs[i].second, std::max(20.0f, bmax - bx - space::sm));
        const float w = measure(f.regular, type::body, label.c_str()).x + space::sm;
        ImRect cr(ImVec2(bx - 2, h.Min.y + 6), ImVec2(bx + w, h.Max.y - 6));
        ImGui::PushID(static_cast<int>(i));
        Hit hit = interact("crumb", cr);
        ImGui::PopID();
        const bool last = i + 1 == crumbs.size();
        if (hit.hover > 0 && !last)
            dl->AddRectFilled(cr.Min, cr.Max, rgb(0x2a2f39, static_cast<int>(160 * hit.hover)), radius::field);
        text(dl, ImVec2(bx + 2, centerY(f.regular, type::body, h.Min.y, h.Max.y)), last ? f.medium : f.regular,
             type::body, last ? color::text : color::textDim, label.c_str());
        if (hit.clicked && !last) {
            m_folder = crumbs[i].first;
            m_query.clear();
            m_types = 0;
            m_scroll = 0;
        }
        bx += w + space::xs;
    }
}

void AssetBrowser::folderTree(ImDrawList*, ImRect r) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::PushClipRect(r.Min, r.Max, true);
    ImGui::PushID("tree");
    const std::vector<std::string> folders = m_index.folders();
    std::vector<std::pair<std::string, int>> rows;  // shown folders and depth
    for (const std::string& p : folders) {
        int depth = p.empty() ? 0 : 1 + static_cast<int>(std::count(p.begin(), p.end(), '/'));
        // Hidden while an ancestor is closed.
        bool shown = true;
        for (std::string a = p; shown && !a.empty();) {
            const size_t s = a.rfind('/');
            a = s == std::string::npos ? std::string() : a.substr(0, s);
            shown = !m_collapsed.count(a) || !m_collapsed.at(a);
        }
        if (shown) rows.push_back({p, depth});
    }
    const float contentH = static_cast<float>(rows.size()) * size::row + space::sm * 2;
    if (r.Contains(io.MousePos) && io.MouseWheel != 0 && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        m_treeScroll -= io.MouseWheel * size::row * 3;
    m_treeScroll = std::clamp(m_treeScroll, 0.0f, std::max(0.0f, contentH - r.GetHeight()));
    float y = r.Min.y + space::sm - m_treeScroll;
    const std::string rootName = projectName(m_index.project());
    for (const auto& [p, depth] : rows) {
        ImRect rr(ImVec2(r.Min.x + space::xs, y), ImVec2(r.Max.x - space::xs, y + size::row));
        y += size::row;
        if (rr.Max.y < r.Min.y || rr.Min.y > r.Max.y) continue;
        bool hasChildren = false;
        for (const std::string& q : folders)
            if (!q.empty() && q != p && (p.empty() ? q.find('/') == std::string::npos : q.rfind(p + "/", 0) == 0)) {
                hasChildren = true;
                break;
            }
        const bool expanded = !m_collapsed.count(p) || !m_collapsed.at(p);
        const std::string label = p.empty() ? rootName : baseName(p);
        TreeRow row;
        row.depth = depth;
        row.icon = expanded && hasChildren ? icon::folderOpen : icon::folder;
        row.iconColor = typeColor(AssetType::Folder);
        row.label = label.c_str();
        row.hasChildren = hasChildren;
        row.expanded = expanded;
        row.selected = p == m_folder && m_query.empty() && !m_types;
        Hit h = treeRow(("f:" + p).c_str(), rr, row);
        nameRect("assets.tree/" + (p.empty() ? std::string(".") : p), rr);  // scripted tests
        m_folderTargets.push_back({ImRect(ImMax(rr.Min, r.Min), ImMin(rr.Max, r.Max)), p});
        // Right-click: the folder's menu, as its tile in the grid has; the
        // project root (no tile) has the grid's own menu, for the root (#161).
        if (h.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_menuFor = p;
            m_menuIn = p;
            m_openMenu = true;
            m_menuPos = io.MousePos;
        }
        if (h.clicked) {
            if (hasChildren && io.MousePos.x < rr.Min.x + space::xs + depth * 16.0f + 16)
                m_collapsed[p] = expanded;
            else {
                m_folder = p;
                m_query.clear();
                m_types = 0;
                m_scroll = 0;
            }
        }
    }
    ImGui::PopID();
    ImGui::PopClipRect();
}

void AssetBrowser::itemInput(const AssetEntry& e, ImRect r, bool hovered) {
    if (e.type == AssetType::Folder) m_folderTargets.push_back({r, e.path});
    nameRect("assets.item/" + e.path, r);  // scripted tests
    if (!hovered) return;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_selected = e.path;
        m_pressed = e.path;
        m_dragging = false;
    }
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        m_pressed.clear();
        openEntry(e);
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        m_selected = e.path;
        m_menuFor = e.path;
        m_openMenu = true;
        m_menuPos = ImGui::GetIO().MousePos;
    }
}

void AssetBrowser::files(ImDrawList* dl, ImRect r, editor::Document& doc) {
    ImGuiIO& io = ImGui::GetIO();
    Fonts& f = fonts();
    editor::AssetFilter filter{m_folder, m_query, m_types};
    const std::vector<const AssetEntry*> items = editor::filterAssets(m_index, filter);
    m_shown.clear();
    for (const AssetEntry* e : items) {
        m_shown.push_back(e->path);
        ui::sound::keep("file/" + e->path);
    }
    // A rename whose file has gone or scrolled out of the list ends.
    if (!m_renaming.empty() && std::find(m_shown.begin(), m_shown.end(), m_renaming) == m_shown.end())
        m_renaming.clear();
    const ImRect inner(r.Min + ImVec2(space::sm, space::sm), r.Max - ImVec2(space::sm, 0));
    const int cols = m_list ? 1 : std::max(1, static_cast<int>((inner.GetWidth() + kGap) / (kTileW + kGap)));
    const float itemH = m_list ? kRowH : kTileH + kGap;
    const int rowsN = (static_cast<int>(items.size()) + cols - 1) / cols;
    const float listTop = m_list ? kRowH : 0;  // the list's column header
    const float contentH = listTop + rowsN * itemH + space::sm;
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (r.Contains(io.MousePos) && io.MouseWheel != 0 && !popup) m_scroll -= io.MouseWheel * itemH * (m_list ? 3 : 1);
    if (m_scrollToSelected) {
        m_scrollToSelected = false;
        const auto it = std::find(m_shown.begin(), m_shown.end(), m_selected);
        if (it != m_shown.end()) {
            const float top = listTop + float((it - m_shown.begin()) / cols) * itemH;
            if (top < m_scroll)
                m_scroll = top;
            else if (top + itemH > m_scroll + inner.GetHeight())
                m_scroll = top + itemH - inner.GetHeight();
        }
    }
    m_scroll = std::clamp(m_scroll, 0.0f, std::max(0.0f, contentH - inner.GetHeight()));

    ImGui::PushClipRect(r.Min, r.Max, true);
    ImGui::PushID("files");
    if (items.empty()) {
        const char* msg = !m_query.empty() ? "No files match the search."
                          : m_types        ? "No files of this type."
                                           : "This folder is empty.";
        textCentered(dl, inner, f.regular, type::body, color::textFaint, msg);
    }
    if (m_list && !items.empty()) {
        const float y = inner.Min.y - m_scroll;
        const float cName = inner.Min.x + space::sm, cType = inner.Max.x - 300, cSize = inner.Max.x - 190,
                    cUsed = inner.Max.x - 110;
        for (auto [x, label] :
             {std::pair<float, const char*>{cName + 26, "Name"}, {cType, "Type"}, {cSize, "Size"}, {cUsed, "Used by"}})
            text(dl, ImVec2(x, centerY(f.medium, type::label, y, y + kRowH)), f.medium, type::label, color::textFaint,
                 label);
        dl->AddLine(ImVec2(inner.Min.x, y + kRowH - 1), ImVec2(inner.Max.x, y + kRowH - 1), color::border);
    }
    const bool hoverArea = r.Contains(io.MousePos) && !popup;
    bool overItem = false;
    // A rename commits after the loop: it rescans the index, which frees the
    // entries `items` points at (the rest of the loop would read them).
    std::optional<std::string> renameTo;
    for (size_t i = 0; i < items.size(); ++i) {
        const AssetEntry& e = *items[i];
        const int col = static_cast<int>(i) % cols, row = static_cast<int>(i) / cols;
        ImRect ir;
        if (m_list)
            ir = ImRect(ImVec2(inner.Min.x, inner.Min.y + listTop + row * itemH - m_scroll),
                        ImVec2(inner.Max.x, inner.Min.y + listTop + (row + 1) * itemH - m_scroll));
        else
            ir = ImRect(
                ImVec2(inner.Min.x + col * (kTileW + kGap), inner.Min.y + row * itemH - m_scroll),
                ImVec2(inner.Min.x + col * (kTileW + kGap) + kTileW, inner.Min.y + row * itemH - m_scroll + kTileH));
        if (ir.Max.y < r.Min.y || ir.Min.y > r.Max.y) continue;
        ImGui::PushID(e.path.c_str());
        // An audio file's Play button. It comes before the tile, which then leaves the mouse to it.
        const bool audio = e.type == AssetType::Audio;
        const std::string soundKey = "file/" + e.path;
        const ImVec2 playAt = m_list ? ImVec2(ir.Max.x - 300 - space::sm - 10, ir.GetCenter().y)
                                     : ImVec2(ir.GetCenter().x + kThumb * 0.5f - 10, ir.Min.y + 8 + kThumb - 10);
        const bool sounding = audio && ui::sound::playing(soundKey);
        Hit play;
        bool overPlay = false;
        if (audio) {
            const ImRect full(playAt - ImVec2(10, 10), playAt + ImVec2(10, 10));
            ImRect pr = full;
            pr.ClipWith(r);
            play = interact("play", pr);
            nameRect("assets.play/" + e.path, full);
            overPlay = pr.Contains(io.MousePos);
            if (play.clicked) {
                m_soundError.clear();
                if (sounding)
                    ui::sound::stop();
                else
                    ui::sound::play(soundKey, absPath(doc.projectRoot(), e.path));
            }
            if (play.hovered) tooltip(sounding ? "Stop" : "Play the file");
            if (const std::string why = ui::sound::error(soundKey); !why.empty() && why != m_soundError) {
                m_soundError = why;
                notice(e.name + ": " + why, true);
            }
        }
        ImRect hitR = ir;
        hitR.ClipWith(r);
        Hit h = interact("item", hitR);
        const bool hovered = ImGui::IsItemHovered() && hoverArea && !overPlay;
        overItem = overItem || hovered;
        itemInput(e, ir, hovered);
        const bool selected = e.path == m_selected;
        const bool renaming = e.path == m_renaming;
        if (selected) {
            dl->AddRectFilled(ir.Min, ir.Max, color::accentSoft, radius::card);
            dl->AddRect(ir.Min, ir.Max, m_focused ? color::accent : withAlpha(color::accent, 120), radius::card);
        } else if (h.hover > 0) {
            dl->AddRectFilled(ir.Min, ir.Max, rgb(0x2a2f39, static_cast<int>(170 * h.hover)), radius::card);
        }
        const size_t used = e.type == AssetType::Folder ? 0 : m_refs.to(m_index, e.path).size();
        int tw = 0, th = 0;
        const unsigned tex = e.type == AssetType::Texture ? thumbnail(e, &tw, &th) : 0;
        const std::string nameShown = e.type == AssetType::Folder ? e.name : e.name;
        ImRect nameField;
        float nameX = 0;
        if (m_list) {
            const float cType = ir.Max.x - 300, cSize = ir.Max.x - 190, cUsed = ir.Max.x - 110;
            float x = ir.Min.x + space::sm;
            if (tex) {
                ImRect t(ImVec2(x, ir.Min.y + 3), ImVec2(x + 18, ir.Max.y - 3));
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, t.Min, t.Max);
            } else {
                text(dl, ImVec2(x, centerY(f.medium, type::icon, ir.Min.y, ir.Max.y)), f.medium, type::icon - 1,
                     typeColor(e.type), typeIcon(e.type));
            }
            nameX = x + 26;
            const float nameEnd = audio ? playAt.x - 10 : cType;
            nameField = ImRect(ImVec2(nameX - 4, ir.Min.y + 1), ImVec2(nameEnd - space::sm, ir.Max.y - 1));
            if (!renaming)
                text(dl, ImVec2(nameX, centerY(f.regular, type::body, ir.Min.y, ir.Max.y)), f.regular, type::body,
                     color::text, fit(f.regular, type::body, e.name, nameEnd - nameX - space::md).c_str());
            text(dl, ImVec2(cType, centerY(f.regular, type::label, ir.Min.y, ir.Max.y)), f.regular, type::label,
                 color::textDim, editor::assetTypeName(e.type));
            if (e.type != AssetType::Folder) {
                text(dl, ImVec2(cSize, centerY(f.regular, type::label, ir.Min.y, ir.Max.y)), f.regular, type::label,
                     color::textDim, editor::sizeLabel(e.size).c_str());
                const std::string u = used               ? std::to_string(used) + (used == 1 ? " use" : " uses")
                                      : e.madeBy.empty() ? "Not used"
                                                         : "Import output";
                text(dl, ImVec2(cUsed, centerY(f.regular, type::label, ir.Min.y, ir.Max.y)), f.regular, type::label,
                     used ? color::textDim : color::textFaint, u.c_str());
            }
        } else {
            ImRect t(ImVec2(ir.GetCenter().x - kThumb * 0.5f, ir.Min.y + 8),
                     ImVec2(ir.GetCenter().x + kThumb * 0.5f, ir.Min.y + 8 + kThumb));
            if (tex && tw > 0 && th > 0) {
                const float s = std::min(kThumb / tw, kThumb / th);
                const ImVec2 sz(tw * s, th * s);
                const ImVec2 o = t.GetCenter() - sz * 0.5f;
                dl->AddRectFilled(o - ImVec2(1, 1), o + sz + ImVec2(1, 1), color::field, 2);
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, o, o + sz);
            } else {
                dl->AddRectFilled(t.Min, t.Max, e.type == AssetType::Folder ? 0 : color::raised, radius::card);
                ImGui::PushFont(f.medium, 30.0f);
                const ImVec2 is = ImGui::CalcTextSize(typeIcon(e.type));
                ImGui::PopFont();
                dl->AddText(f.medium, 30.0f, t.GetCenter() - is * 0.5f + ImVec2(0, 2), typeColor(e.type),
                            typeIcon(e.type));
            }
            if (used && e.type != AssetType::Folder) {
                // A dot on the thumbnail: something in a scene points at it.
                dl->AddCircleFilled(ImVec2(t.Max.x - 2, t.Min.y + 2), 4.0f, color::good, 12);
                dl->AddCircle(ImVec2(t.Max.x - 2, t.Min.y + 2), 4.5f, color::panel, 12, 1.5f);
            }
            const std::string label = fit(f.regular, type::label, nameShown, kTileW - 8);
            const float lw = measure(f.regular, type::label, label.c_str()).x;
            const float ly = t.Max.y + 6;
            nameX = ir.Min.x + 6;
            nameField = ImRect(ImVec2(ir.Min.x + 2, ly - 3), ImVec2(ir.Max.x - 2, ly + 19));
            if (!renaming) {
                text(dl, ImVec2(ir.GetCenter().x - lw * 0.5f, ly), f.regular, type::label, color::text, label.c_str());
                std::string meta = e.type == AssetType::Texture && tw ? std::to_string(tw) + " x " + std::to_string(th)
                                                                      : editor::assetTypeName(e.type);
                meta = fit(f.regular, type::caption, meta, kTileW - 8);
                const float mw = measure(f.regular, type::caption, meta.c_str()).x;
                text(dl, ImVec2(ir.GetCenter().x - mw * 0.5f, ly + 16), f.regular, type::caption, color::textFaint,
                     meta.c_str());
            }
        }
        if (audio) {
            dl->AddCircleFilled(playAt, 10, play.hovered ? color::accent : color::field, 20);
            dl->AddCircle(playAt, 10, sounding ? color::accent : color::border, 20);
            const char* glyph = sounding ? icon::square : icon::play;
            const ImVec2 gs = measure(f.medium, 11, glyph);
            text(dl, playAt - gs * 0.5f, f.medium, 11, play.hovered ? color::text : typeColor(e.type), glyph);
        }
        if (renaming) {
            if (m_renameStart) {
                beginTextEdit("rename", stemOf(e));
                m_renameStart = false;
            }
            std::string typed;
            TextEdit res = textEdit("rename", nameField, f.regular, m_list ? type::body : type::label, nameX,
                                    nameField.Max.x - 4, &typed);
            if (res == TextEdit::Commit) {
                renameTo = typed;
            } else if (res == TextEdit::Cancel || res == TextEdit::Inactive) {
                m_renaming.clear();
            }
        }
        if (h.hovered && !overPlay && !m_dragging) {
            std::string tip = e.path;
            if (e.type != AssetType::Folder)
                tip += "\n" + std::string(editor::assetTypeName(e.type)) + ", " + editor::sizeLabel(e.size);
            if (!e.madeBy.empty()) tip += "\nWritten by the import of " + e.madeBy;
            if (used) tip += "\nUsed by " + std::to_string(used) + (used == 1 ? " field" : " fields");
            tooltip(tip.c_str());
        }
        ImGui::PopID();
    }
    if (renameTo) {
        commitRename(doc, *renameTo);
        m_renaming.clear();
    }
    // A click on empty space clears the selection; a right-click opens the folder's menu.
    if (hoverArea && !overItem) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_selected.clear();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_selected.clear();
            m_menuFor.clear();
            m_menuIn = m_folder;
            m_openMenu = true;
            m_menuPos = io.MousePos;
        }
    }
    ImGui::PopID();
    ImGui::PopClipRect();
}

void AssetBrowser::footer(ImDrawList* dl, ImRect r) {
    Fonts& f = fonts();
    dl->AddLine(ImVec2(r.Min.x, r.Min.y), ImVec2(r.Max.x, r.Min.y), color::border);
    const float y = centerY(f.regular, type::label, r.Min.y, r.Max.y);
    std::string s;
    ImU32 col = color::textFaint;
    if (const AssetEntry* e = m_index.find(m_selected)) {
        s = e->path;
        if (e->type != AssetType::Folder) {
            s += "  \xc2\xb7  " + editor::sizeLabel(e->size);
            const std::vector<editor::AssetRef> refs = m_refs.to(m_index, e->path);
            if (!refs.empty()) {
                const editor::AssetRef& a = refs.front();
                s += "  \xc2\xb7  Used by " + (a.object.empty() ? a.field : a.object) +
                     (refs.size() > 1 ? " and " + std::to_string(refs.size() - 1) + " more" : "");
            } else if (!e->madeBy.empty()) {
                s += "  \xc2\xb7  Written by the import of " + e->madeBy;
            } else {
                s += "  \xc2\xb7  Not used by any scene";
            }
        }
        col = color::textDim;
    } else {
        s = std::to_string(m_shown.size()) + (m_shown.size() == 1 ? " item" : " items");
        if (!m_query.empty())
            s += " matching \"" + m_query + "\" in " + (m_folder.empty() ? std::string("the project") : m_folder);
        s += "  \xc2\xb7  Drag a file onto the scene or an inspector field";
    }
    s = fit(f.regular, type::label, s, r.GetWidth() - space::md * 2);
    text(dl, ImVec2(r.Min.x + space::md, y), f.regular, type::label, col, s.c_str());
}

}  // namespace ui
