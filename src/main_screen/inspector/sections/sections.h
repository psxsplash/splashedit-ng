#pragma once

#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// inspector()'s number row, which defaults to 2 decimals.
struct NumberRow {
    std::function<std::string(const char*, const char*, const char*, float, const char*, const char*, float, float,
                              const std::function<void(splash::Object&, float)>&, int)>
        fn;
    std::string operator()(const char* id, const char* label, const char* tip, float v, const char* unit,
                           const char* key, float lo, float hi, const std::function<void(splash::Object&, float)>& set,
                           int decimals = 2) const {
        return fn(id, label, tip, v, unit, key, lo, hi, set, decimals);
    }
};

// A caption under a section's rows, wrapped to the card, named `id` for
// scripted tests; y moves past it.
inline void namedCaption(ImDrawList* dl, Fonts& f, float x0, float x1, float& y, const std::string& id,
                         const std::string& t, ImU32 col) {
    const float tx = x0 + space::sm, w = x1 - space::sm - tx;
    const ImVec2 at(tx, y + space::xs);
    const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
    dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
    nameRect(id, ImRect(at, at + ts));
    y += ts.y + space::xs + space::sm;
}

// The object inspector's locals and row helpers, as its sections (one
// component each, in inspector/sections/) read and advance them. Each
// member refers to inspector()'s own local or holds its lambda; the ones
// defined further down are set when inspector() reaches them.
struct ObjectInspector {
    State& st;
    ImDrawList* dl;
    const ImRect& r;
    editor::Document& doc;
    const viewport::Ps1View& view;
    Fonts& f;
    float& y;
    const std::optional<editor::ObjectPath>& target;
    const splash::Object*& o;
    float& x0;
    float& x1;
    const bool& partOfPrefab;
    std::optional<float>& lockedFrom;
    const editor::ObjectPath& path;
    std::string& offVia;
    const float& lw;
    const float& rowH;
    bool& folded;
    float& top;
    std::function<ImRect(const char*, const char*, const char*)> row;
    std::function<void(bool)> fold;
    std::function<void(float)> sectionEnd;
    std::function<bool(const char*, const char*, const std::string&, const char*)> card;
    std::function<bool(const char*, editor::AssetStatus, const std::string&, const std::string&)> fileCard;
    std::function<void(const FieldEdit&, const std::string&, const std::function<void(splash::Object&)>&)> commit;
    std::function<SectionMenu*(editor::ComponentKind)> menuOf;
    // Set as inspector() defines them.
    std::function<void(const char*, const std::string&)> report{};
    std::string* meshColLine = nullptr;
    std::string* materialLines = nullptr;
    std::string* uvOffLine = nullptr;
    std::string* audioLine = nullptr;
    std::string* skinLine = nullptr;
    std::string* interactLine = nullptr;
    std::string* texHolesLine = nullptr;
    std::string* flatColLine = nullptr;
    std::string* paintLine = nullptr;
    std::string* paletteLine = nullptr;
    std::function<void(const char*, const char*, const char*, bool, void (*)(splash::Object&))> toggleRow{};
    std::function<void(float)> dimFrom{};
    std::function<void(const char*, editor::ComponentKind)> compSection{};
    NumberRow number{};
    std::function<void()> navNotes{};
    std::function<void(const char*, const char*, const splash::NavBakeSettings&, float, float,
                       splash::NavBakeSettings* (*)(splash::Object&))>
        navCells{};
    std::function<void(const char*, const char*, const splash::NavBakeSettings&,
                       splash::NavBakeSettings* (*)(splash::Object&))>
        navBake{};
    std::function<void(const std::string&, ImRect)> nameVec3{};
};

// sections/in_game.cpp
void inGameSection(ObjectInspector& cx);
// sections/prefab_import.cpp
void prefabInstanceSection(ObjectInspector& cx);
void modelImportSection(ObjectInspector& cx);
// sections/mesh.cpp
void meshSection(ObjectInspector& cx);
void shineSection(ObjectInspector& cx, const ImRect& add, float& bottom);
// sections/levels_of_detail.cpp
void lodSection(ObjectInspector& cx, float& bottom);
// sections/collider_light_script.cpp
void colliderSection(ObjectInspector& cx);
void lightSection(ObjectInspector& cx);
void scriptSection(ObjectInspector& cx);
// sections/player_nav_room.cpp
void playerSection(ObjectInspector& cx);
void navigationSection(ObjectInspector& cx);
void triggerSection(ObjectInspector& cx);
void hitBoxSection(ObjectInspector& cx);
void roomSection(ObjectInspector& cx);
// sections/terrain_walkoff_portal.cpp
void terrainSection(ObjectInspector& cx);
void walkoffSection(ObjectInspector& cx);
void portalSection(ObjectInspector& cx);
// sections/interact_audio_skin.cpp
void interactableSection(ObjectInspector& cx);
void audioSection(ObjectInspector& cx);
void skinSection(ObjectInspector& cx);
// sections/agent_path.cpp
void agentSection(ObjectInspector& cx);
void pathSection(ObjectInspector& cx);
void followPathSection(ObjectInspector& cx);
// sections/camera_particles_decal.cpp
void fixedCameraSection(ObjectInspector& cx);
void particlesSection(ObjectInspector& cx);
void decalSection(ObjectInspector& cx);

}  // namespace mainscreen
