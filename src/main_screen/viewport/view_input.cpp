#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// Local-space bounds of a mesh, loaded and cached by project path until the
// document's assets change (a reimport or a new pivot rewrites the file).
// Empty when the mesh is missing or unreadable.
const std::optional<splash::Bounds>& localBounds(const editor::Document& doc, const std::string& path) {
    static editor::MeshBoundsCache cache;
    return cache.local(doc, path);
}

void fitHitBox(const editor::Document& doc, splash::Object& o) {
    if (!o.hitBox || !o.mesh || o.mesh->mesh.empty()) return;
    const std::optional<splash::Bounds>& b = localBounds(doc, o.mesh->mesh);
    if (!b) return;
    splash::Vec3 size = b->extents * 2.0f;
    if (o.hitBox->shape == splash::TriggerShape::Sphere) size.x = size.y = size.z = std::max({size.x, size.y, size.z});
    if (o.hitBox->shape == splash::TriggerShape::Cylinder) size.x = size.z = std::max(size.x, size.z);
    o.hitBox->center = b->center;
    o.hitBox->size = size;
}

// World AABB of the selected object's mesh in GL space, or a small box at its
// origin when it has no usable mesh.
void selectedBoxGl(const editor::Document& doc, const splash::FlatObject& fo, viewport::Vec3* lo, viewport::Vec3* hi) {
    if (fo.object->mesh && !fo.object->mesh->mesh.empty()) {
        if (const std::optional<splash::Bounds>& lb = localBounds(doc, fo.object->mesh->mesh)) {
            splash::Vec3 wmin, wmax;
            editor::worldBox(*lb, fo.localToWorld, &wmin, &wmax);
            *lo = toGl(wmin);
            *hi = toGl(wmax);
            return;
        }
    }
    splash::Vec3 p = fo.localToWorld.position();
    *lo = toGl({p.x - 0.25f, p.y - 0.25f, p.z - 0.25f});
    *hi = toGl({p.x + 0.25f, p.y + 0.25f, p.z + 0.25f});
}

// GL-space bounds of the selection, or of the whole scene with nothing selected.
static bool frameBounds(const editor::Document& doc, const viewport::Ps1View& view,
                        const std::vector<splash::FlatObject>& flats, viewport::Vec3* lo, viewport::Vec3* hi) {
    // Several selected: the box around all of them (#263).
    if (doc.selectionCount() > 1) {
        bool any = false;
        for (const editor::ObjectPath& p : doc.selectedPaths()) {
            const splash::Object* ob = doc.object(p);
            for (const splash::FlatObject& fo : flats)
                if (ob && fo.object == ob) {
                    viewport::Vec3 a, b;
                    selectedBoxGl(doc, splash::facedObject(fo, view.cameraRotation()), &a, &b);
                    if (!any) *lo = a, *hi = b;
                    *lo = {std::min(lo->x, a.x), std::min(lo->y, a.y), std::min(lo->z, a.z)};
                    *hi = {std::max(hi->x, b.x), std::max(hi->y, b.y), std::max(hi->z, b.z)};
                    any = true;
                    break;
                }
        }
        if (any) return true;
    }
    if (const splash::Object* sel = doc.selected())
        for (const splash::FlatObject& fo : flats)
            if (fo.object == sel) {
                selectedBoxGl(doc, splash::facedObject(fo, view.cameraRotation()), lo, hi);
                return true;
            }
    return view.sceneBounds(lo, hi);
}

// Puts the camera's pivot on the selection (or the scene) and backs off to fit it.
static void frameSelection(const editor::Document& doc, viewport::Ps1View& view,
                           const std::vector<splash::FlatObject>& flats) {
    viewport::Vec3 lo, hi;
    if (!frameBounds(doc, view, flats, &lo, &hi)) return;
    viewport::Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    viewport::Vec3 e{(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f};
    view.frame(c, std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z));
}

// The selected object's world origin (GL space) and identity, for Shift+F.
static bool selectedOrigin(const editor::Document& doc, const std::vector<splash::FlatObject>& flats, const void** id,
                           viewport::Vec3* at) {
    const splash::Object* sel = doc.selected();
    if (!sel) return false;
    for (const splash::FlatObject& fo : flats)
        if (fo.object == sel) {
            *id = sel;
            *at = toGl(fo.localToWorld.position());
            return true;
        }
    return false;
}

// Unity's Quaternion.LookRotation(forward, up), both unit and orthogonal.
static splash::Quat lookRotation(splash::Vec3 f, splash::Vec3 u) {
    splash::Vec3 r{u.y * f.z - u.z * f.y, u.z * f.x - u.x * f.z, u.x * f.y - u.y * f.x};
    float m00 = r.x, m01 = u.x, m02 = f.x, m10 = r.y, m11 = u.y, m12 = f.y, m20 = r.z, m21 = u.z, m22 = f.z;
    splash::Quat q;
    float tr = m00 + m11 + m22;
    if (tr > 0) {
        float k = std::sqrt(tr + 1) * 2;
        q = {(m21 - m12) / k, (m02 - m20) / k, (m10 - m01) / k, k / 4};
    } else if (m00 > m11 && m00 > m22) {
        float k = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {k / 4, (m01 + m10) / k, (m02 + m20) / k, (m21 - m12) / k};
    } else if (m11 > m22) {
        float k = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(m01 + m10) / k, k / 4, (m12 + m21) / k, (m02 - m20) / k};
    } else {
        float k = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(m02 + m20) / k, (m12 + m21) / k, k / 4, (m10 - m01) / k};
    }
    return editor::quatNormalize(q);
}

// Ctrl+Shift+F: moves and turns the selection to where the camera is and
// how it looks, like Unity's Align With View.
static void alignWithView(editor::Document& doc, const viewport::Ps1View& view,
                          const std::vector<splash::FlatObject>& flats) {
    const std::optional<editor::ObjectPath> path = doc.selection();
    if (!path) return;
    viewport::Vec3 s, u, f, e = view.ortho() ? view.pivot() : view.eye();
    view.basis(&s, &u, &f);
    splash::Vec3 worldPos{e.x, e.y, -e.z};
    splash::Quat worldRot = lookRotation({f.x, f.y, -f.z}, {u.x, u.y, -u.z});
    const splash::Object* par = doc.parent(*path);
    const splash::FlatObject* pf = nullptr;
    for (const splash::FlatObject& fo : flats)
        if (par && fo.object == par) pf = &fo;
    splash::Vec3 pos = pf ? worldToParentDelta(&pf->localToWorld, worldPos - pf->localToWorld.position()) : worldPos;
    splash::Quat rot = worldRot;
    if (pf) {
        splash::Quat inv{-pf->worldRotation.x, -pf->worldRotation.y, -pf->worldRotation.z, pf->worldRotation.w};
        rot = editor::quatNormalize(editor::quatMul(inv, worldRot));
    }
    doc.edit(*path, [&](splash::Object& ob) {
        ob.transform.position = pos;
        ob.transform.rotation = rot;
    });
}

// The wheel and the pan drag on the picture itself, for the zoom.
static void zoomWheel(State& st, ImRect r) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel == 0) return;
    const ImVec2 at = (io.MousePos - r.Min) / r.GetSize();
    st.pictureZoom.wheel(at.x, at.y, io.MouseWheel);
}

static void zoomDrag(State& st, ImRect r) {
    const ImVec2 d = ImGui::GetIO().MouseDelta / r.GetSize();
    st.pictureZoom.drag(d.x, d.y);
}

// With the UI alone nothing of the scene takes the mouse: only the zoom does.
void pictureInput(State& st, ImRect r) {
    ImGuiContext& g = *GImGui;
    const ImGuiID id = ImGui::GetID("##picture");
    ImGui::SetCursorScreenPos(r.Min);
    ImGui::ItemSize(r.GetSize());
    ImGui::ItemAdd(r, id);
    const bool hovered = ImGui::ItemHoverable(r, id, 0);
    if (hovered && g.ActiveId == 0)
        for (int b : {0, 2})
            if ((b == 2 || st.tool == 0) && ImGui::IsMouseClicked(b)) {
                ImGui::SetActiveID(id, g.CurrentWindow);
                ImGui::FocusWindow(g.CurrentWindow);
                st.vpButton = b;
                break;
            }
    if (g.ActiveId == id && st.vpButton >= 0) {
        if (ImGui::IsMouseDown(st.vpButton)) {
            zoomDrag(st, r);
            if (st.pictureZoom.zoomed()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        } else {
            ImGui::ClearActiveID();
            st.vpButton = -1;
        }
    }
    if (hovered) zoomWheel(st, r);
}

// Mouse and keys over the viewport, registered after the overlays so the
// toolbars, icons and gizmo take the mouse first. Unity's Scene view
// controls: RMB looks around, and with it held WASD/QE fly (Shift faster,
// the wheel sets the speed); Alt+LMB orbits the pivot, Alt+RMB zooms,
// MMB (or LMB with the hand tool) pans, the wheel zooms to the pivot. F
// frames the selection, Shift+F also follows it, Ctrl+Shift+F aligns it
// with the view. Effects show from the next frame's render.
void viewportInput(State& st, ImRect r, editor::Document& doc, viewport::Ps1View& view,
                   const std::vector<splash::FlatObject>& flats) {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& g = *GImGui;
    ImGuiID id = ImGui::GetID("##viewport");
    ImGui::SetCursorScreenPos(r.Min);
    ImGui::ItemSize(r.GetSize());
    ImGui::ItemAdd(r, id);
    bool hovered = ImGui::ItemHoverable(r, id, 0);
    if (hovered && g.ActiveId == 0)
        for (int b = 0; b < 3; ++b)
            if (ImGui::IsMouseClicked(b)) {
                ImGui::SetActiveID(id, g.CurrentWindow);
                ImGui::FocusWindow(g.CurrentWindow);
                st.vpButton = b;
                st.vpDragged = false;
                st.vpAlt = io.KeyAlt;
                st.flyHeld = 0;
                break;
            }
    enum { None, Select, Look, Orbit, Zoom, Pan } mode = None;
    if (g.ActiveId == id && st.vpButton >= 0) {
        if (st.vpButton == 0) mode = st.vpAlt ? Orbit : st.tool == 0 ? Pan : Select;
        if (st.vpButton == 1) mode = st.vpAlt ? Zoom : Look;
        if (st.vpButton == 2) mode = Pan;
    }
    bool moved = false;
    if (mode != None) {
        if (ImGui::IsMouseDown(st.vpButton)) {
            if (ImGui::IsMouseDragPastThreshold(st.vpButton)) st.vpDragged = true;
            ImVec2 d = io.MouseDelta;
            if (st.vpDragged && (d.x != 0 || d.y != 0)) {
                if (mode == Look) view.lookAround(d.x, d.y);
                if (mode == Orbit) view.orbit(d.x, d.y);
                if (mode == Pan && st.pictureZoomable) zoomDrag(st, r);
                if (mode == Pan && !st.pictureZoomable) view.pan(d.x, d.y, r.GetHeight());
                if (mode == Zoom) view.dolly((std::fabs(d.x) > std::fabs(d.y) ? -d.x : d.y) * 0.03f);
                moved = mode == Pan || mode == Look;  // orbit and zoom keep a Shift+F follow
            }
            if (mode == Look) {
                // Flythrough: camera-space WASD + Q down / E up, accelerating while held.
                viewport::Vec3 dir;
                if (ImGui::IsKeyDown(ImGuiKey_D)) dir.x += 1;
                if (ImGui::IsKeyDown(ImGuiKey_A)) dir.x -= 1;
                if (ImGui::IsKeyDown(ImGuiKey_E)) dir.y += 1;
                if (ImGui::IsKeyDown(ImGuiKey_Q)) dir.y -= 1;
                if (ImGui::IsKeyDown(ImGuiKey_W)) dir.z += 1;
                if (ImGui::IsKeyDown(ImGuiKey_S)) dir.z -= 1;
                if (dir.x != 0 || dir.y != 0 || dir.z != 0) {
                    st.flyHeld += io.DeltaTime;
                    float speed = st.flySpeed * (1 + std::min(st.flyHeld, 2.0f) * 1.5f) * (io.KeyShift ? 4.0f : 1.0f);
                    float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
                    float k = speed * io.DeltaTime / len;
                    view.fly({dir.x * k, dir.y * k, dir.z * k});
                    moved = true;
                } else {
                    st.flyHeld = 0;
                }
                if (hovered && io.MouseWheel != 0) {
                    st.flySpeed = std::clamp(st.flySpeed * std::pow(1.2f, io.MouseWheel), 0.05f, 200.0f);
                    st.flySpeedShownUntil = ImGui::GetTime() + 1.0;
                }
            }
            if (st.vpDragged && mode != Select)
                ImGui::SetMouseCursor(mode == Pan ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Arrow);
        } else {
            // A left click that did not drag selects what is under the mouse, or clears the selection.
            if (mode == Select && !st.vpDragged && r.Contains(io.MousePos)) {
                std::optional<int> hit = view.pick(io.MousePos, r.Min, r.GetSize());
                std::vector<editor::ObjectPath> paths = doc.flatPaths();
                // Ctrl or Shift+click adds the object to the selection or takes
                // it away, and leaves the selection alone on empty space (#263).
                const bool add = io.KeyCtrl || io.KeyShift;
                if (hit && *hit >= 0 && (size_t)*hit < paths.size()) {
                    const editor::ObjectPath p = pickTarget(doc, paths[(size_t)*hit]);
                    if (add)
                        doc.toggleSelected(p);
                    else
                        doc.select(p);
                } else if (!add) {
                    doc.select(std::nullopt);
                }
            }
            ImGui::ClearActiveID();
            st.vpButton = -1;
            st.flyHeld = 0;
        }
    }
    if (hovered && io.MouseWheel != 0 && mode != Look) {
        if (st.pictureZoomable)
            zoomWheel(st, r);
        else
            view.dolly(io.MouseWheel);
    }

    // Shift+F follow: stays on until the camera is panned or flown, or the selection changes.
    const void* selId = nullptr;
    viewport::Vec3 selAt;
    bool haveSel = selectedOrigin(doc, flats, &selId, &selAt);
    if (moved || !haveSel || selId != st.followObject) st.follow = false;
    if (st.follow) {
        view.translate({selAt.x - st.followAt[0], selAt.y - st.followAt[1], selAt.z - st.followAt[2]});
        st.followAt[0] = selAt.x, st.followAt[1] = selAt.y, st.followAt[2] = selAt.z;
    }

    const bool keys = !io.WantTextInput && !(st.play.gameFocus && st.play.cons[0].game.attached());
    if ((keys && io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F, false)) || st.alignRequest)
        alignWithView(doc, view, flats);
    st.alignRequest = false;
    if ((keys && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) || st.frameRequest) {
        frameSelection(doc, view, flats);
        st.follow = keys && io.KeyShift && !st.frameRequest && haveSel;
        st.followObject = selId;
        st.followAt[0] = selAt.x, st.followAt[1] = selAt.y, st.followAt[2] = selAt.z;
    }
    st.frameRequest = false;
    // Just into prefab mode: the whole prefab in view (the root alone may be an empty group).
    if (st.framePrefab) {
        viewport::Vec3 lo, hi;
        if (view.sceneBounds(&lo, &hi)) {
            const viewport::Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
            const viewport::Vec3 e{(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f};
            view.frame(c, std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z));
        }
        st.framePrefab = false;
    }

    // The fly speed, shown for a moment after the wheel changes it.
    if (ImGui::GetTime() < st.flySpeedShownUntil) {
        Fonts& f = fonts();
        char b[32];
        std::snprintf(b, sizeof b, "Speed %.2f", st.flySpeed);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 ts = measure(f.medium, type::label, b);
        ImVec2 c = r.GetCenter();
        ImRect chip(c - ImVec2(ts.x / 2 + 12, 14), c + ImVec2(ts.x / 2 + 12, 14));
        dl->AddRectFilled(chip.Min, chip.Max, rgb(0x0e1014, 210), radius::pill);
        textCentered(dl, chip, f.medium, type::label, color::text, b);
    }
}

// The controller on port 1, from the keyboard and the first connected gamepad,
// the keyboard only while the Game view has focus.
uint16_t hostPad(bool keyboard) {
    struct Map {
        ImGuiKey key;
        uint16_t bit;
    };
    static const Map gamepad[] = {
        {ImGuiKey_GamepadDpadUp, padbit::up},       {ImGuiKey_GamepadDpadDown, padbit::down},
        {ImGuiKey_GamepadDpadLeft, padbit::left},   {ImGuiKey_GamepadDpadRight, padbit::right},
        {ImGuiKey_GamepadLStickUp, padbit::up},     {ImGuiKey_GamepadLStickDown, padbit::down},
        {ImGuiKey_GamepadLStickLeft, padbit::left}, {ImGuiKey_GamepadLStickRight, padbit::right},
        {ImGuiKey_GamepadStart, padbit::start},     {ImGuiKey_GamepadBack, padbit::select},
        {ImGuiKey_GamepadFaceDown, padbit::cross},  {ImGuiKey_GamepadFaceRight, padbit::circle},
        {ImGuiKey_GamepadFaceLeft, padbit::square}, {ImGuiKey_GamepadFaceUp, padbit::triangle},
        {ImGuiKey_GamepadL1, padbit::l1},           {ImGuiKey_GamepadR1, padbit::r1},
        {ImGuiKey_GamepadL2, padbit::l2},           {ImGuiKey_GamepadR2, padbit::r2},
    };
    uint16_t pad = 0xffff;
    for (const Map& m : gamepad)
        if (ImGui::IsKeyDown(m.key)) pad &= (uint16_t)~m.bit;
    return pad & keyboardPad(keyboard);
}

// The keyboard's pad alone (hostPad's keys), while the Game view has focus.
uint16_t keyboardPad(bool keyboard) {
    struct Map {
        ImGuiKey key;
        uint16_t bit;
    };
    static const Map map[] = {
        {ImGuiKey_UpArrow, padbit::up},     {ImGuiKey_DownArrow, padbit::down},
        {ImGuiKey_LeftArrow, padbit::left}, {ImGuiKey_RightArrow, padbit::right},
        {ImGuiKey_Enter, padbit::start},    {ImGuiKey_Backspace, padbit::select},
        {ImGuiKey_Z, padbit::cross},        {ImGuiKey_X, padbit::circle},
        {ImGuiKey_A, padbit::square},       {ImGuiKey_S, padbit::triangle},
        {ImGuiKey_Q, padbit::l1},           {ImGuiKey_W, padbit::r1},
        {ImGuiKey_1, padbit::l2},           {ImGuiKey_2, padbit::r2},
    };
    uint16_t pad = 0xffff;
    if (!keyboard || ImGui::GetIO().WantTextInput) return pad;
    for (const Map& m : map)
        if (ImGui::IsKeyDown(m.key)) pad &= (uint16_t)~m.bit;
    return pad;
}

// Every connected gamepad, opened through SDL and in SDL's order (ImGui's
// backend reads only one), as pad masks. Ones gone since the last call are
// closed.
std::vector<uint16_t> hostGamepads() {
    static std::vector<std::pair<SDL_JoystickID, SDL_Gamepad*>> open;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    std::vector<std::pair<SDL_JoystickID, SDL_Gamepad*>> now;
    for (int i = 0; i < n; ++i) {
        auto it = std::find_if(open.begin(), open.end(), [&](const auto& o) { return o.first == ids[i]; });
        if (it != open.end()) {
            now.push_back(*it);
            it->second = nullptr;
        } else if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) {
            now.push_back({ids[i], g});
        }
    }
    for (const auto& o : open)
        if (o.second) SDL_CloseGamepad(o.second);
    open = std::move(now);
    SDL_free(ids);
    struct Map {
        SDL_GamepadButton button;
        uint16_t bit;
    };
    static const Map map[] = {
        {SDL_GAMEPAD_BUTTON_DPAD_UP, padbit::up},       {SDL_GAMEPAD_BUTTON_DPAD_DOWN, padbit::down},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, padbit::left},   {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, padbit::right},
        {SDL_GAMEPAD_BUTTON_START, padbit::start},      {SDL_GAMEPAD_BUTTON_BACK, padbit::select},
        {SDL_GAMEPAD_BUTTON_SOUTH, padbit::cross},      {SDL_GAMEPAD_BUTTON_EAST, padbit::circle},
        {SDL_GAMEPAD_BUTTON_WEST, padbit::square},      {SDL_GAMEPAD_BUTTON_NORTH, padbit::triangle},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, padbit::l1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, padbit::r1},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, 1 << 1},        {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 1 << 2},  // L3, R3
    };
    // The left stick past ImGui's dead zone stands in for the D-pad, as hostPad does.
    const int dead = 8000;
    std::vector<uint16_t> masks;
    for (const auto& o : open) {
        uint16_t pad = 0xffff;
        for (const Map& m : map)
            if (SDL_GetGamepadButton(o.second, m.button)) pad &= (uint16_t)~m.bit;
        const int lx = SDL_GetGamepadAxis(o.second, SDL_GAMEPAD_AXIS_LEFTX),
                  ly = SDL_GetGamepadAxis(o.second, SDL_GAMEPAD_AXIS_LEFTY);
        if (lx < -dead) pad &= (uint16_t)~padbit::left;
        if (lx > dead) pad &= (uint16_t)~padbit::right;
        if (ly < -dead) pad &= (uint16_t)~padbit::up;
        if (ly > dead) pad &= (uint16_t)~padbit::down;
        if (SDL_GetGamepadAxis(o.second, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > dead) pad &= (uint16_t)~padbit::l2;
        if (SDL_GetGamepadAxis(o.second, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > dead) pad &= (uint16_t)~padbit::r2;
        masks.push_back(pad);
    }
    return masks;
}

}  // namespace mainscreen
