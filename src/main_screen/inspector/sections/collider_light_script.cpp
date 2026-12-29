#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void colliderSection(ObjectInspector& cx) {
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& removeFlag = cx.removeFlag;
    auto& toggleRow = cx.toggleRow;
    if (o->collider) {
        top = y;
        fold(section("s_col", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::square, kind::collider, "Collider", true,
                     true, true, removeFlag(editor::ComponentKind::Collider)));
        y += 34 + space::xs;
        // Menu order follows the tooltip: Static, Dynamic, None.
        const splash::ColliderKind kinds[3] = {splash::ColliderKind::Static, splash::ColliderKind::Dynamic,
                                               splash::ColliderKind::None};
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), o->collider->kind) - std::begin(kinds));
        const ImRect shapeRow =
            row("lshape", "Shape", "Static never moves. Dynamic can be moved by scripts. None turns collision off.");
        nameRect("obj.shape", shapeRow);  // its items are shape/<label>
        int pick = dropdownMenu("shape", shapeRow, nullptr, colliderLabel(o->collider->kind),
                                {"Static", "Dynamic", "None"}, cur);
        if (pick >= 0) doc.edit(path, [&](splash::Object& ob) { ob.collider->kind = kinds[pick]; });
        // Only static colliders are in the navigation bake, which reads it.
        if (o->collider->kind == splash::ColliderKind::Static)
            toggleRow("platform", "Platform", kPlatformTip, o->collider->platform,
                      [](splash::Object& ob) { ob.collider->platform = !ob.collider->platform; });
        sectionEnd(top);
    }
}

void lightSection(ObjectInspector& cx) {
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& card = cx.card;
    auto& commit = cx.commit;
    auto& removeFlag = cx.removeFlag;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    if (o->light) {
        const splash::LightComponent& l = *o->light;
        top = y;
        bool flipLight = false;
        fold(section("s_light", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::lightbulb, kind::light, "Light", true,
                     l.enabled, true, removeFlag(editor::ComponentKind::Light), &flipLight));
        if (flipLight) doc.edit(path, [](splash::Object& ob) { ob.light->enabled = !ob.light->enabled; });
        y += 34 + space::xs;
        // Menu order follows the tooltip: Point, Spot, Directional.
        const splash::LightKind kinds[3] = {splash::LightKind::Point, splash::LightKind::Spot,
                                            splash::LightKind::Directional};
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), l.kind) - std::begin(kinds));
        int pick = dropdownMenu(
            "lkind",
            row("llkind", "Type", "Point shines in every direction, spot in a cone, directional from far away."),
            nullptr, lightKindLabel(l.kind), {"Point", "Spot", "Directional"}, cur);
        // Only point lights can be runtime lights (the scene file refuses others).
        if (pick >= 0)
            doc.edit(path, [&](splash::Object& ob) {
                ob.light->kind = kinds[pick];
                if (ob.light->kind != splash::LightKind::Point) ob.light->runtime = false;
            });
        if (l.kind == splash::LightKind::Point) {
            toggleRow("lruntime", "Runtime",
                      "Lit on the console instead of baked into vertex colours, so Lua, blocks and timeline light "
                      "tracks can find "
                      "this light by its object name and switch, move or recolour it. At most 16 per scene.",
                      l.runtime, [](splash::Object& ob) { ob.light->runtime = !ob.light->runtime; });
            // The export ships the first 16 active runtime lights in tree order
            // (splashpack.cpp, kMaxSceneLights) and warns about the rest.
            std::vector<std::string> runtimeNames;
            for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                if (fo.activeInHierarchy && fo.object->light && fo.object->light->runtime)
                    runtimeNames.push_back(fo.object->name);
            constexpr size_t kMaxRuntimeLights = 16;
            std::string over;
            if (l.runtime && runtimeNames.size() > kMaxRuntimeLights) {
                std::string dropped;
                for (size_t i = kMaxRuntimeLights; i < runtimeNames.size(); i++)
                    dropped += (dropped.empty() ? "" : ", ") + runtimeNames[i];
                over = "The scene has " + std::to_string(runtimeNames.size()) +
                       " runtime point lights and the PS1 holds " + std::to_string(kMaxRuntimeLights) +
                       "; left out: " + dropped + ". Turn Runtime off on lights that never change while the game runs.";
                if (card("lruntimemax", "Too many runtime lights", over, "Turn Runtime off"))
                    doc.edit(path, [](splash::Object& ob) { ob.light->runtime = false; });
            }
            report("runtimelights", over.empty() ? std::string() : "light: " + over);
        }
        const ImRect colRow = row("llcol", "Colour", "The colour of the light. Click to pick one.");
        nameRect("obj.lcol", colRow);
        const ColorFieldHit lHit = colorField("lcol", colRow, l.color, "obj.lcol");
        if (lHit.clicked) ImGui::OpenPopup("##lcolpick");
        // Paste from the field's right-click menu: one undo step.
        if (lHit.pasted) doc.edit(path, [&](splash::Object& ob) { ob.light->color = *lHit.pasted; });
        // Right-aligned under the field (above it near the screen's bottom), so it stays on screen.
        placePopupBelow("##lcolpick", colRow, ImVec2(1, 0));
        pushPopupStyle();
        if (ImGui::BeginPopup("##lcolpick")) {
            float c[3] = {l.color[0], l.color[1], l.color[2]};
            ImGui::SetNextItemWidth(220);
            if (ImGui::ColorPicker3(
                    "##lcolwheel", c,
                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
                doc.edit(path, [&](splash::Object& ob) { ob.light->color = {c[0], c[1], c[2]}; }, "lcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("obj.lcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        float lv = l.intensity;
        commit(numberField("lint", row("llint", "Intensity", "How bright the light is. 1 is normal."),
                           fmtShort(l.intensity).c_str(), nullptr, 0, nullptr, &lv),
               "lint", [&](splash::Object& ob) { ob.light->intensity = std::max(0.0f, lv); });
        if (l.kind != splash::LightKind::Directional) {
            float rv = l.range;
            commit(numberField("lrange", row("llrange", "Range", "How far the light reaches before it fades out."),
                               fmtShort(l.range).c_str(), "m", 0, nullptr, &rv),
                   "lrange", [&](splash::Object& ob) { ob.light->range = std::max(0.0f, rv); });
        }
        if (l.kind == splash::LightKind::Spot) {
            float sv = l.spotAngle;
            commit(numberField("lspot", row("llspot", "Spot angle", "Width of the cone of light."),
                               fmtShort(l.spotAngle).c_str(), "\xc2\xb0", 0, nullptr, &sv),
                   "lspot", [&](splash::Object& ob) { ob.light->spotAngle = splash::clampv(sv, 1.0f, 179.0f); });
            float iv = l.innerSpotAngle;
            const ImRect innerRow = row("llinner", "Inner angle",
                                        "Inside this cone the light is at full strength; it fades out toward the spot "
                                        "angle. 0 fades from 80% of the spot angle.");
            nameRect("obj.linner", innerRow);
            commit(numberField("linner", innerRow, fmtShort(l.innerSpotAngle).c_str(), "\xc2\xb0", 0, nullptr, &iv),
                   "linner", [&](splash::Object& ob) {
                       ob.light->innerSpotAngle = splash::clampv(iv, 0.0f, ob.light->spotAngle);
                   });
        }
        sectionEnd(top);
    }
}

void scriptSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& lw = cx.lw;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& fileCard = cx.fileCard;
    auto& removeFlag = cx.removeFlag;
    if (o->script) {
        const std::string& lua = o->script->lua;
        top = y;
        fold(section("s_script", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::script, kind::script, "Script", true,
                     true, true, removeFlag(editor::ComponentKind::Script)));
        y += 34 + space::xs;
        bool found = doc.fileExists(lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Lua), path, "lua", "obj.lua",
                      row("llua", "File", "The script, blocks or Lua, that runs for this object. Click to pick one."),
                      icon::fileCode, found ? kind::script : color::warn, lua.empty() ? "None" : fileName(lua).c_str(),
                      nullptr) |
            // No file yet: the field and New blocks / New Lua below say so, a "not found" card would not.
            fileCard("fixlua", found || lua.empty() ? editor::AssetStatus::Ok : editor::AssetStatus::Missing, lua,
                     std::string()))
            pickAsset(AssetSlot::Lua, path);
        if (!lua.empty()) {
            if (button("editlua", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::fileCode,
                       found ? "Edit script" : "Create script", ButtonKind::Secondary, nullptr,
                       "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, lua);
        } else {
            if (auto lang = newScriptButtons(
                    "newblocks", "newlua", ImVec2(x0 + space::sm + lw, y + space::xxs), x1 - space::sm,
                    o->interactable ? "Writes scripts/<object name>.blocks with 'when created' and 'when the player "
                                      "interacts' stacks, and opens it."
                                    : "Writes scripts/<object name>.blocks with a when-created stack, and opens it.",
                    o->interactable ? "Writes scripts/<object name>.lua with onCreate and onInteract ready to fill in, "
                                      "and opens it."
                                    : "Writes scripts/<object name>.lua with onCreate ready to fill in, and opens it."))
                newScript(st, doc, &path, *lang);
        }
        y += size::field + space::sm;
        sectionEnd(top);
    }
}

}  // namespace mainscreen
