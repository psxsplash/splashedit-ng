#include "main_screen/main_screen_internal.h"

namespace mainscreen {

std::optional<ClipInfo> clipInfo(const std::filesystem::path& file) {
    struct Seen {
        std::filesystem::file_time_type time;
        uintmax_t size = 0;
        std::optional<ClipInfo> info;
    };
    static std::map<std::filesystem::path, Seen> cache;
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(file, ec);
    if (ec) return std::nullopt;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) return std::nullopt;
    auto it = cache.find(file);
    if (it != cache.end() && it->second.time == time && it->second.size == size) return it->second.info;
    Seen s{time, size, std::nullopt};
    try {
        const splash::AnimClip c = splash::loadAnim(file);
        s.info = ClipInfo{c.name, c.loop};
    } catch (const std::exception&) {
    }
    cache[file] = s;
    return s.info;
}

// Whether the clip file `file` loops; nullopt when it does not read.
std::optional<bool> clipLoops(const std::filesystem::path& file) {
    const std::optional<ClipInfo> i = clipInfo(file);
    return i ? std::optional<bool>(i->loop) : std::nullopt;
}

// `t` cut with "..." to fit `w` at the label size.
std::string fitWidth(const std::string& t, float w) {
    Fonts& f = fonts();
    if (measure(f.regular, type::label, t.c_str()).x <= w) return t;
    std::string s = t;
    while (!s.empty() && measure(f.regular, type::label, (s + "...").c_str()).x > w) {
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80)
            s.pop_back();  // a whole UTF-8 character
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

// Several objects selected (#263): the inspector shows what they all have.
// A field whose values differ reads "mixed"; an edit sets the value on every
// one of them as one undo step (a scrub merges into one until released).
// Typed transform values set that one axis on all (all on the same Y). A
// scrub on a mixed field moves each by the drag instead, so each keeps its
// offset, each clamped on its own. The
// components whose inspectors are files, lists or painting are edited one
// object at a time: they are named in a card at the end.
// The blob shadow size `o` gets when switched to Blob: its own once set,
// else fitted to the object's footprint (splash::shadow::sizeForFootprint).
float blobShadowSize(const editor::Document& doc, const splash::Object& o) {
    const splash::MeshComponent& m = *o.mesh;
    float size = m.shadowSize;
    if (size == splash::MeshComponent{}.shadowSize && !m.mesh.empty())
        if (const std::optional<splash::Bounds>& lb = localBounds(doc, m.mesh))
            for (const splash::FlatObject& placed : splash::flatten(doc.scene())) {
                if (placed.object != &o) continue;
                // Square on for a mesh that faces the camera, whichever way it was placed.
                const splash::FlatObject fo = splash::facedObject(placed, {});
                const splash::Vec3 lo = lb->min(), hi = lb->max();
                splash::Vec3 wmin, wmax;
                for (int c = 0; c < 8; ++c) {
                    const splash::Vec3 w =
                        fo.localToWorld.point({c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z});
                    wmin = c == 0 ? w : splash::vmin(wmin, w);
                    wmax = c == 0 ? w : splash::vmax(wmax, w);
                }
                size = splash::shadow::sizeForFootprint(wmax.x - wmin.x, wmax.z - wmin.z);
                break;
            }
    return size;
}

void multiInspector(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    std::vector<editor::ObjectPath> paths;
    std::vector<const splash::Object*> objs;
    for (const editor::ObjectPath& p : doc.selectedPaths())
        if (const splash::Object* o = doc.object(p)) paths.push_back(p), objs.push_back(o);
    if (objs.empty()) return;
    const splash::Object& prim = *objs.back();  // the primary is last
    auto all = [&](const std::function<bool(const splash::Object&)>& pred) {
        for (const splash::Object* o : objs)
            if (!pred(*o)) return false;
        return true;
    };
    // Scripted tests: what each field shows, once per change.
    auto reportField = [&](const std::string& id, const std::string& shown) {
        if (!namedRectsOn()) return;
        static std::map<std::string, std::string> last;
        std::string& l = last[id];
        if (l == shown) return;
        l = shown;
        std::printf("inspector: %s %s\n", id.c_str(), shown.c_str());
        std::fflush(stdout);
    };
    auto editAll = [&](const std::function<void(splash::Object&)>& fn, const std::string& key = {}) {
        doc.editMany(paths, fn, key);
    };
    // A scrub on a mixed field moves each object by the drag from its own
    // value when the drag began (ui::scrubOffset), kept here until release;
    // a typed +n, *n, /n works on each from its own the same way (ui::eachValue).
    // Once begun it goes on so until release, even when the values meet.
    struct MixedScrub {
        std::string key;
        std::vector<editor::ObjectPath> paths;
        std::vector<splash::Vec3> from;  // per object, as `paths`; a number field uses x
    };
    static MixedScrub mixedScrub;
    auto scrubbingMixed = [&](const std::string& key) { return mixedScrub.key == key && mixedScrub.paths == paths; };
    // Each object's value when the scrub on `key` began, read with `get` on its first frame.
    auto scrubStart = [&](const std::string& key, const std::function<splash::Vec3(const splash::Object&)>& get) {
        if (!scrubbingMixed(key)) {
            mixedScrub = {key, paths, {}};
            for (const splash::Object* o : objs) mixedScrub.from.push_back(get(*o));
        }
        return [](const editor::ObjectPath& p) {
            for (size_t k = 0; k < mixedScrub.paths.size(); ++k)
                if (mixedScrub.paths[k] == p) return mixedScrub.from[k];
            return splash::Vec3{};
        };
    };
    auto scrubEnd = [&] { mixedScrub = {}; };
    constexpr float kNoLimit = std::numeric_limits<float>::infinity();

    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    nameRect("obj.panel", ImRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1)));
    static float scroll = 0;
    static std::vector<editor::ObjectPath> scrolled;
    if (scrolled != paths) {
        scrolled = paths;
        scroll = 0;
    }
    const float top0 = y;
    y -= scroll;
    float x0 = r.Min.x + space::md, x1 = r.Max.x - space::md;

    // Header: how many, which one is primary, and their on/off switch.
    {
        ImRect ic(ImVec2(x0, y), ImVec2(x0 + 40, y + 40));
        dl->AddRectFilled(ic.Min, ic.Max, (color::accentHover & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
        textCentered(dl, ic, f.medium, type::icon + 3, color::accentHover, icon::layers);
        const std::string title = std::to_string(objs.size()) + " objects";
        const ImVec2 np(ic.Max.x + space::md, y + 2);
        text(dl, np, f.semibold, type::title, color::text, title.c_str());
        nameRect("obj.multi", ImRect(np, np + measure(f.semibold, type::title, title.c_str())));
        const std::string sub = "Last picked: " + prim.name;
        text(dl, ImVec2(ic.Max.x + space::md, y + 22), f.regular, type::caption, color::textFaint, sub.c_str());
        const bool allOn = all([](const splash::Object& o) { return o.active; });
        const ImRect tr(ImVec2(x1 - 30, y + 12), ImVec2(x1, y + 28));
        nameRect("obj.active", tr);
        if (toggle("objactive", tr, allOn)) editAll([allOn](splash::Object& ob) { ob.active = !allOn; });
        tooltip("Off leaves these objects out of the game entirely. When some are off, a click turns them all on.");
        y += 40 + space::lg;
    }
    if (std::any_of(paths.begin(), paths.end(), [&](const editor::ObjectPath& p) { return doc.inInstance(p); })) {
        const char* note = "Some of these are part of a prefab: edits here leave them as they are.";
        text(dl, ImVec2(x0, y), f.regular, type::caption, color::warn, note);
        y += 16 + space::md;
    }

    const float lw = 96, rowH = 32;
    auto row = [&](const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    };
    bool folded = false;
    auto fold = [&](bool open) {
        folded = !open;
        if (folded) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    };
    auto sectionEnd = [&](float top) {
        endSectionCard(dl, !folded, x0, x1, top, y);
        folded = false;
    };
    // The three fields of a Vec3 row, named obj.<id>.x/y/z.
    auto nameVec3 = [&](const char* id, ImRect rr) {
        const float w = (rr.GetWidth() - space::xs * 2) / 3;
        for (int i = 0; i < 3; ++i)
            nameRect(std::string("obj.") + id + "." + "xyz"[i],
                     ImRect(ImVec2(rr.Min.x + i * (w + space::xs), rr.Min.y),
                            ImVec2(rr.Min.x + i * (w + space::xs) + w, rr.Max.y)));
    };
    // A Vec3 row: each axis shows the primary's value or "mixed"; an edit sets
    // that axis alone on every object (`set` gets the axis and the value).
    // Also returns which axes are mixed.
    auto vec3Row = [&](const char* id, const char* lid, const char* label, const char* tip,
                       const std::function<splash::Vec3(const splash::Object&)>& get, std::string (*fmt)(float),
                       const std::function<void(splash::Object&, int, float)>& set, ImRect* rowOut = nullptr) {
        const splash::Vec3 pv = get(prim);
        std::string shown[3];
        bool mixed[3] = {};
        float ed[3] = {pv.x, pv.y, pv.z};
        for (int i = 0; i < 3; ++i) {
            shown[i] = fmt(ed[i]);
            for (const splash::Object* o : objs)
                if (fmt(get(*o)[i]) != shown[i]) mixed[i] = true;
            reportField(std::string(id) + "." + "xyz"[i], mixed[i] ? "mixed" : shown[i]);
        }
        const ImRect rr = row(lid, label, tip);
        nameVec3(id, rr);
        if (rowOut) *rowOut = rr;
        FieldEdit fe = vec3Field(id, rr, mixed[0] ? "mixed" : shown[0].c_str(), mixed[1] ? "mixed" : shown[1].c_str(),
                                 mixed[2] ? "mixed" : shown[2].c_str(), nullptr, ed, mixed);
        return std::make_tuple(fe, std::array<float, 3>{ed[0], ed[1], ed[2]},
                               std::array<bool, 3>{mixed[0], mixed[1], mixed[2]});
    };
    auto fmtF = [](float v) { return fmtFixed(v); };
    auto fmtS = [](float v) { return fmtShort(v); };

    // A switch over every object: on when all are on; a click sets all to the other.
    auto toggleAll = [&](const char* id, const char* label, const char* tip,
                         const std::function<bool(const splash::Object&)>& get,
                         const std::function<void(splash::Object&, bool)>& set) {
        const bool allOn = all(get);
        const bool mixed = !allOn && !all([&](const splash::Object& o) { return !get(o); });
        reportField(id, mixed ? "mixed" : allOn ? "on" : "off");
        const std::string lid = std::string("l") + id;
        ImRect fr = row(lid.c_str(), label, tip);
        ImRect sw(ImVec2(fr.Min.x, fr.GetCenter().y - 8), ImVec2(fr.Min.x + 30, fr.GetCenter().y + 8));
        nameRect(std::string("obj.") + id, sw);
        if (toggle(id, sw, allOn, mixed)) editAll([&](splash::Object& ob) { set(ob, !allOn); });
        if (mixed)
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, fr.Min.y, fr.Max.y)), f.regular,
                 type::caption, color::textFaint, "mixed");
    };
    // Start active, as with one object (shown while all of them are on):
    // off loads them hidden, with no collision, until a script or cutscene switches them on.
    // Not with a spawn pool among them: its copies always load off.
    if (all([](const splash::Object& o) { return o.active && o.spawnPool <= 0; })) {
        toggleAll(
            "startactive", "Start active",
            "Off loads these objects hidden and without collision. Scripts (Entity.SetActive) and cutscenes can switch "
            "them on. "
            "When they differ, a click turns it on for all.",
            [](const splash::Object& o) { return o.startActive; },
            [](splash::Object& ob, bool v) { ob.startActive = v; });
        y += space::md;
    }

    // Transform.
    float top = y;
    fold(section("s_transform", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::move, color::textDim, "Transform",
                 true, true, false));
    y += 34 + space::xs;
    {
        auto posOf = [](const splash::Object& o) { return o.transform.position; };
        auto [fe, v, mx] = vec3Row("pos", "lpos", "Position",
                                   "Where each object sits, in metres, relative to its parent.", posOf, fmtF, nullptr);
        if (fe.changed) {
            const int i = fe.index;
            const float nv = v[i];
            const std::string key = "mpos." + std::to_string(i);
            if (fe.perValue() && (mx[i] || scrubbingMixed(key))) {
                auto from = scrubStart(key, posOf);
                doc.editEach(
                    paths,
                    [&](const editor::ObjectPath& p, splash::Object& ob) {
                        component(ob.transform.position, i) =
                            ui::eachValue(fe, from(p)[i], nv, -kNoLimit, kNoLimit, false);
                    },
                    key);
            } else {
                editAll([i, nv](splash::Object& ob) { component(ob.transform.position, i) = nv; }, key);
            }
        }
        if (fe.done) {
            scrubEnd();
            doc.endMerge();
        }
    }
    {
        auto rotOf = [](const splash::Object& o) { return eulerDegrees(o.transform.rotation); };
        auto [fe, v, mx] =
            vec3Row("rot", "lrot", "Rotation", "Rotation around each axis, in degrees.", rotOf, fmtS, nullptr);
        if (fe.changed) {
            const int i = fe.index;
            const float nv = v[i];
            const std::string key = "mrot." + std::to_string(i);
            if (fe.perValue() && (mx[i] || scrubbingMixed(key))) {
                // Each from its own angles at the start, so the other two axes do not drift.
                auto from = scrubStart(key, rotOf);
                doc.editEach(
                    paths,
                    [&](const editor::ObjectPath& p, splash::Object& ob) {
                        splash::Vec3 e = from(p);
                        component(e, i) = ui::eachValue(fe, e[i], nv, -kNoLimit, kNoLimit, false);
                        ob.transform.rotation = quatFromEuler(e);
                    },
                    key);
            } else {
                editAll(
                    [i, nv](splash::Object& ob) {
                        splash::Vec3 e = eulerDegrees(ob.transform.rotation);
                        component(e, i) = nv;
                        ob.transform.rotation = quatFromEuler(e);
                    },
                    key);
            }
        }
        if (fe.done) {
            scrubEnd();
            doc.endMerge();
        }
    }
    {
        // The Scale lock, as with one object: each object keeps its own proportions.
        const float lx = x0 + space::sm + lw - 4, ly = y + rowH * 0.5f;
        const ImRect lr(ImVec2(lx - 22, ly - 11), ImVec2(lx, ly + 11));
        nameRect("obj.scllock", lr);
        bool& on = st.play.tools.scaleLock;
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        const bool flip = iconButton(
            "scllock", lr, icon::scaleLock(on), on,
            on ? "Scale locked: editing one axis scales all three by the same factor, each object from its own scale"
               : "Lock the scale's proportions: editing one axis scales all three by the same factor");
        ImGui::PopItemFlag();
        if (flip) {
            on = !on;
            st.scaleLockFromMany.clear();
            if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
        }
    }
    {
        auto sclOf = [](const splash::Object& o) { return o.transform.scale; };
        auto [fe, v, mx] = vec3Row("scl", "lscl", "Scale", "Size multiplier on each axis.", sclOf, fmtF, nullptr);
        if (fe.changed) {
            const int i = fe.index;
            const float nv = v[i];
            const std::string key = "mscl." + std::to_string(i);
            if (fe.perValue() && (mx[i] || scrubbingMixed(key))) {
                // Each axis from its own start by the drag; locked, the other two follow in proportion.
                auto from = scrubStart(key, sclOf);
                const bool lock = st.play.tools.scaleLock;
                doc.editEach(
                    paths,
                    [&](const editor::ObjectPath& p, splash::Object& ob) {
                        const splash::Vec3 f0 = from(p);
                        const float to = ui::eachValue(fe, f0[i], nv, -kNoLimit, kNoLimit, false);
                        if (lock)
                            ob.transform.scale = editor::lockedScale(f0, i, to);
                        else
                            component(ob.transform.scale, i) = to;
                    },
                    key);
            } else if (st.play.tools.scaleLock) {
                // Every frame of a scrub scales each object from where the edit began.
                bool same = st.scaleLockFromMany.size() == paths.size();
                for (size_t k = 0; same && k < paths.size(); ++k) same = st.scaleLockFromMany[k].first == paths[k];
                if (!same) {
                    st.scaleLockFromMany.clear();
                    for (size_t k = 0; k < paths.size(); ++k)
                        st.scaleLockFromMany.push_back({paths[k], objs[k]->transform.scale});
                }
                doc.editEach(
                    paths,
                    [&](const editor::ObjectPath& p, splash::Object& ob) {
                        splash::Vec3 from = ob.transform.scale;
                        for (const auto& [lp, s] : st.scaleLockFromMany)
                            if (lp == p) from = s;
                        ob.transform.scale = editor::lockedScale(from, i, nv);
                    },
                    "mscl." + std::to_string(i));
            } else {
                editAll([i, nv](splash::Object& ob) { component(ob.transform.scale, i) = nv; },
                        "mscl." + std::to_string(i));
            }
        }
        if (fe.done) {
            st.scaleLockFromMany.clear();
            scrubEnd();
            doc.endMerge();
        }
    }
    sectionEnd(top);

    // A dropdown over every object: "mixed" while they differ.
    auto pickRow = [&](const char* id, const char* lid, const char* label, const char* tip, int cur, bool mixed,
                       const char* curLabel, std::initializer_list<const char*> items) {
        const ImRect rr = row(lid, label, tip);
        nameRect(std::string("obj.") + id, rr);
        reportField(id, mixed ? "mixed" : curLabel);
        return dropdownMenu(id, rr, nullptr, mixed ? "mixed" : curLabel, items, mixed ? -1 : cur);
    };
    // A number over every object.
    auto num = [&](const char* id, const char* label, const char* tip,
                   const std::function<float(const splash::Object&)>& get, const char* unit, float lo, float hi,
                   const std::function<void(splash::Object&, float)>& set, int decimals = 2) {
        const float pv = get(prim);
        const std::string shown = fmtShort(pv, decimals);
        bool mixed = false;
        for (const splash::Object* o : objs)
            if (fmtShort(get(*o), decimals) != shown) mixed = true;
        reportField(id, mixed ? "mixed" : shown);
        float nv = pv;
        const std::string lid = std::string("l") + id;
        const ImRect fr = row(lid.c_str(), label, tip);
        nameRect(std::string("obj.") + id, fr);
        FieldEdit fe = numberField(id, fr, mixed ? "mixed" : shown.c_str(), unit, 0, nullptr, &nv, false, mixed);
        const std::string key = std::string("m.") + id;
        if (fe.changed && fe.perValue() && (mixed || scrubbingMixed(key))) {
            // Each from its own start by the drag, clamped on its own.
            auto from = scrubStart(key, [&](const splash::Object& o) { return splash::Vec3{get(o), 0, 0}; });
            doc.editEach(
                paths,
                [&](const editor::ObjectPath& p, splash::Object& ob) {
                    set(ob, ui::eachValue(fe, from(p).x, nv, lo, hi, decimals == 0));
                },
                key);
        } else if (fe.changed) {
            const float v = splash::clampv(nv, lo, hi);
            editAll([&](splash::Object& ob) { set(ob, v); }, key);
        }
        if (fe.done) {
            scrubEnd();
            doc.endMerge();
        }
    };
    auto compSection = [&](const char* id, editor::ComponentKind k) {
        ObjectLook lk = lookOf(k);
        fold(section(id, ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), lk.icon, lk.color, editor::info(k).label, true,
                     true, false));
        y += 34 + space::xs;
    };
    auto has = [&](editor::ComponentKind k) {
        return all([k](const splash::Object& o) { return editor::hasComponent(o, k); });
    };

    // Mesh: the settings that are not tied to each object's model (the model,
    // its materials, paint and UV offset part stay one object at a time).
    if (has(editor::ComponentKind::Mesh)) {
        const splash::MeshComponent& m = *prim.mesh;
        top = y;
        compSection("s_mesh", editor::ComponentKind::Mesh);
        {
            const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8,
                                                splash::BitDepth::Bpp16};
            const bool mixed = !all([&](const splash::Object& o) { return o.mesh->bitDepth == m.bitDepth; });
            const int cur = (int)(std::find(std::begin(depths), std::end(depths), m.bitDepth) - std::begin(depths));
            const int pick = pickRow("bpp", "lbpp", "Bit depth",
                                     "Colours the textures keep in VRAM. 4 bpp costs a quarter of 16 bpp.", cur, mixed,
                                     bppLabel(m.bitDepth), {"4 bpp", "8 bpp", "16 bpp"});
            if (pick >= 0) editAll([&](splash::Object& ob) { ob.mesh->bitDepth = depths[pick]; });
        }
        {
            // Menu order follows the labels' enum, as with one object.
            const splash::VertexColorMode modes[4] = {splash::VertexColorMode::Baked, splash::VertexColorMode::Flat,
                                                      splash::VertexColorMode::Mesh, splash::VertexColorMode::Painted};
            const bool mixed = !all([&](const splash::Object& o) { return o.mesh->vertexColors == m.vertexColors; });
            const int cur = (int)(std::find(std::begin(modes), std::end(modes), m.vertexColors) - std::begin(modes));
            const int pick = pickRow(
                "lighting", "llight", "Lighting",
                "How light reaches these meshes. Baked vertex lighting costs nothing at runtime. Painted uses the "
                "colours painted with the Scene view's Paint tool (B).",
                cur, mixed, lightingLabel(m.vertexColors), {"Baked vertex", "Flat", "Mesh colours", "Painted"});
            // Painted starts each from what it shows now when it has no layer that fits.
            if (pick >= 0 && modes[pick] == splash::VertexColorMode::Painted)
                editor::setPaintedModes(doc, paths);
            else if (pick >= 0)
                editAll([&](splash::Object& ob) { ob.mesh->vertexColors = modes[pick]; });
        }
        if (all([](const splash::Object& o) { return o.mesh->vertexColors == splash::VertexColorMode::Flat; })) {
            const std::array<float, 3> fc{m.flatColor[0] / 255.f, m.flatColor[1] / 255.f, m.flatColor[2] / 255.f};
            const bool mixed = !all([&](const splash::Object& o) { return o.mesh->flatColor == m.flatColor; });
            reportField("flatcolor", mixed ? "mixed" : colourHex(fc));
            const ImRect fcRow =
                row("lflatcol", "Flat colour", "The colour every vertex of these meshes gets on the console.");
            nameRect("obj.flatcolor", fcRow);
            auto setFlat = [](const std::array<float, 3>& c) {
                return [c](splash::Object& ob) {
                    for (int k = 0; k < 3; k++)
                        ob.mesh->flatColor[k] = uint8_t(std::lround(std::clamp(c[k], 0.f, 1.f) * 255));
                };
            };
            const ColorFieldHit fcHit = colorField("flatcol", fcRow, fc, "obj.flatcolor", mixed);
            if (fcHit.clicked) ImGui::OpenPopup("##mflatcolpick");
            if (fcHit.pasted) editAll(setFlat({(*fcHit.pasted)[0], (*fcHit.pasted)[1], (*fcHit.pasted)[2]}));
            placePopupBelow("##mflatcolpick", fcRow, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup("##mflatcolpick")) {
                float c[3] = {fc[0], fc[1], fc[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##mflatcolwheel", c,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                            ImGuiColorEditFlags_NoAlpha))
                    editAll(setFlat({c[0], c[1], c[2]}), "mflatcolor");
                nameRect("obj.flatcolorpick", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        }
        {
            // Smoothed normals feed baked vertex and Smooth runtime lighting: shaded, as with one object, unless all
            // use them.
            const bool used = all([](const splash::Object& o) {
                return o.mesh->vertexColors == splash::VertexColorMode::Baked ||
                       (o.mesh->dynamicLighting == splash::DynamicLighting::Smooth && !o.skin);
            });
            const float smoothTop = y;
            toggleAll(
                "smooth", "Smooth normals",
                used ? "Lights the surfaces as if they were smoothly curved, instead of shading each face flat."
                     : "Only Baked vertex lighting and Smooth runtime lighting use it.",
                [](const splash::Object& o) { return o.mesh->smoothNormals; },
                [](splash::Object& ob, bool v) { ob.mesh->smoothNormals = v; });
            if (!used)
                dl->AddRectFilled(ImVec2(x0 + space::sm, smoothTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
        }
        if (!all([](const splash::Object& o) { return bool(o.skin); })) {
            const splash::DynamicLighting lights[4] = {splash::DynamicLighting::Auto, splash::DynamicLighting::On,
                                                       splash::DynamicLighting::Off, splash::DynamicLighting::Smooth};
            const char* names[4] = {"Auto", "On", "Off", "Smooth"};
            const bool mixed =
                !all([&](const splash::Object& o) { return o.mesh->dynamicLighting == m.dynamicLighting; });
            const int cur =
                (int)(std::find(std::begin(lights), std::end(lights), m.dynamicLighting) - std::begin(lights));
            const int pick = pickRow("dynlight", "ldynlight", "Runtime lighting",
                                     "Lighting by runtime lights on the console. Auto lights a mesh if one's range "
                                     "reaches it, each triangle in one shade. "
                                     "Smooth lights every vertex and costs more.",
                                     cur, mixed, names[cur], {"Auto", "On", "Off", "Smooth"});
            if (pick >= 0) editAll([&](splash::Object& ob) { ob.mesh->dynamicLighting = lights[pick]; });
        }
        {
            const bool mixed = !all([&](const splash::Object& o) { return o.mesh->facing == m.facing; });
            const char* const names[3] = {"Off", "Upright", "Full"};
            const int pick = pickRow(
                "facing", "lfacing", "Face camera",
                "Draws each mesh turned to the camera. Upright turns it left and right only. Full also follows the "
                "camera's tilt. A mesh's front is its +Z side.",
                int(m.facing), mixed, names[int(m.facing)], {"Off", "Upright", "Full"});
            if (pick >= 0) editAll([&](splash::Object& ob) { ob.mesh->facing = splash::Facing(pick); });
        }
        {
            const bool mixed = !all([&](const splash::Object& o) { return o.mesh->shadow == m.shadow; });
            const int pick =
                pickRow("shadow", "lshadow", "Shadow",
                        "Drawn on the floor under each object on the console; it fades as the object rises and is gone "
                        "2.5 m up. Blob is a soft dark disc, Silhouette the object's own shape, thrown away from the "
                        "light. At most 32 per scene.",
                        int(m.shadow), mixed, kShadowNames[int(m.shadow)], {"Off", "Blob", "Silhouette"});
            if (pick >= 0) {
                // Switched to Blob with the size never set: each fitted to its own footprint, as with one object.
                std::vector<float> sizes;
                for (const splash::Object* o : objs)
                    sizes.push_back(pick == 1 && o->mesh->shadow != splash::ShadowMode::Blob ? blobShadowSize(doc, *o)
                                                                                             : o->mesh->shadowSize);
                doc.editEach(paths, [&](const editor::ObjectPath& p, splash::Object& ob) {
                    const size_t k = size_t(std::find(paths.begin(), paths.end(), p) - paths.begin());
                    if (pick == 1 && ob.mesh->shadow != splash::ShadowMode::Blob && k < sizes.size())
                        ob.mesh->shadowSize = sizes[k];
                    ob.mesh->shadow = splash::ShadowMode(pick);
                });
            }
        }
        if (all([](const splash::Object& o) { return o.mesh->shadow == splash::ShadowMode::Blob; }))
            num(
                "shadowsize", "Size", "Radius of each blob on the floor while its object stands on it.",
                [](const splash::Object& o) { return o.mesh->shadowSize; }, "m", splash::shadow::kMinSize,
                splash::shadow::kMaxSize, [](splash::Object& ob, float v) { ob.mesh->shadowSize = v; });
        if (all([](const splash::Object& o) { return o.mesh->shadow != splash::ShadowMode::Off; }))
            num(
                "shadowdark", "Darkness",
                "How much the shadows darken the floor (a blob, at its centre): 0 leaves it as it is, 100 turns it "
                "black.",
                [](const splash::Object& o) { return o.mesh->shadowDarkness; }, "%", 0, 100,
                [](splash::Object& ob, float v) { ob.mesh->shadowDarkness = v; });
        toggleAll(
            "hidden", "Hidden",
            "On, the objects are not drawn and have no shadow, but they still collide, trigger and run their scripts.",
            [](const splash::Object& o) { return o.mesh->hidden; },
            [](splash::Object& ob, bool v) { ob.mesh->hidden = v; });
        sectionEnd(top);
    }

    // Collider.
    if (has(editor::ComponentKind::Collider)) {
        top = y;
        compSection("s_col", editor::ComponentKind::Collider);
        const splash::ColliderKind kinds[3] = {splash::ColliderKind::Static, splash::ColliderKind::Dynamic,
                                               splash::ColliderKind::None};
        const splash::ColliderKind pk = prim.collider->kind;
        const bool mixed = !all([pk](const splash::Object& o) { return o.collider->kind == pk; });
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), pk) - std::begin(kinds));
        int pick = pickRow("shape", "lshape", "Shape",
                           "Static never moves. Dynamic can be moved by scripts. None turns collision off.", cur, mixed,
                           colliderLabel(pk), {"Static", "Dynamic", "None"});
        if (pick >= 0) editAll([&](splash::Object& ob) { ob.collider->kind = kinds[pick]; });
        if (all([](const splash::Object& o) { return o.collider->kind == splash::ColliderKind::Static; }))
            toggleAll(
                "platform", "Platform", kPlatformTip, [](const splash::Object& o) { return o.collider->platform; },
                [](splash::Object& ob, bool v) { ob.collider->platform = v; });
        sectionEnd(top);
    }

    // Light.
    if (has(editor::ComponentKind::Light)) {
        const splash::LightComponent& l = *prim.light;
        top = y;
        const bool allOn = all([](const splash::Object& o) { return o.light->enabled; });
        bool flipLight = false;
        fold(section("s_light", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::lightbulb, kind::light, "Light", true,
                     allOn, false, nullptr, &flipLight));
        if (flipLight) editAll([allOn](splash::Object& ob) { ob.light->enabled = !allOn; });
        y += 34 + space::xs;
        const splash::LightKind kinds[3] = {splash::LightKind::Point, splash::LightKind::Spot,
                                            splash::LightKind::Directional};
        const bool kindMixed = !all([&](const splash::Object& o) { return o.light->kind == l.kind; });
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), l.kind) - std::begin(kinds));
        int pick = pickRow("lkind", "llkind", "Type",
                           "Point shines in every direction, spot in a cone, directional from far away.", cur,
                           kindMixed, lightKindLabel(l.kind), {"Point", "Spot", "Directional"});
        if (pick >= 0)
            editAll([&](splash::Object& ob) {
                ob.light->kind = kinds[pick];
                if (ob.light->kind != splash::LightKind::Point) ob.light->runtime = false;
            });
        if (all([](const splash::Object& o) { return o.light->kind == splash::LightKind::Point; }))
            toggleAll(
                "lruntime", "Runtime",
                "Lit on the console instead of baked into vertex colours, so scripts and timelines can find these "
                "lights by name. At most 16 per scene.",
                [](const splash::Object& o) { return o.light->runtime; },
                [](splash::Object& ob, bool v) { ob.light->runtime = v; });
        const bool colMixed = !all([&](const splash::Object& o) { return o.light->color == l.color; });
        reportField("lcol", colMixed ? "mixed" : colourHex(l.color));
        const ImRect colRow = row("llcol", "Colour", "The colour of the lights. Click to pick one for all of them.");
        nameRect("obj.lcol", colRow);
        const ColorFieldHit lHit = colorField("lcol", colRow, l.color, "obj.lcol", colMixed);
        if (lHit.clicked) ImGui::OpenPopup("##lcolpick");
        if (lHit.pasted) editAll([&](splash::Object& ob) { ob.light->color = *lHit.pasted; });
        placePopupBelow("##lcolpick", colRow, ImVec2(1, 0));
        pushPopupStyle();
        if (ImGui::BeginPopup("##lcolpick")) {
            float c[3] = {l.color[0], l.color[1], l.color[2]};
            ImGui::SetNextItemWidth(220);
            if (ImGui::ColorPicker3(
                    "##lcolwheel", c,
                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
                editAll([&](splash::Object& ob) { ob.light->color = {c[0], c[1], c[2]}; }, "mlcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("obj.lcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        num(
            "lint", "Intensity", "How bright the lights are. 1 is normal.",
            [](const splash::Object& o) { return o.light->intensity; }, nullptr, 0, 1e9f,
            [](splash::Object& ob, float v) { ob.light->intensity = v; });
        if (all([](const splash::Object& o) { return o.light->kind != splash::LightKind::Directional; }))
            num(
                "lrange", "Range", "How far the lights reach before they fade out.",
                [](const splash::Object& o) { return o.light->range; }, "m", 0, 1e9f,
                [](splash::Object& ob, float v) { ob.light->range = v; });
        if (all([](const splash::Object& o) { return o.light->kind == splash::LightKind::Spot; })) {
            num(
                "lspot", "Spot angle", "Width of the cone of light.",
                [](const splash::Object& o) { return o.light->spotAngle; }, "\xc2\xb0", 1, 179,
                [](splash::Object& ob, float v) { ob.light->spotAngle = v; });
            num(
                "linner", "Inner angle",
                "Inside this cone the light is at full strength. 0 fades from 80% of the spot angle.",
                [](const splash::Object& o) { return o.light->innerSpotAngle; }, "\xc2\xb0", 0, 179,
                [](splash::Object& ob, float v) { ob.light->innerSpotAngle = std::min(v, ob.light->spotAngle); });
        }
        sectionEnd(top);
    }

    // Script: one file for all of them, picked or dropped on the field.
    if (has(editor::ComponentKind::Script)) {
        const std::string& lua = prim.script->lua;
        top = y;
        compSection("s_script", editor::ComponentKind::Script);
        const bool mixed = !all([&](const splash::Object& o) { return o.script->lua == lua; });
        const bool found = all([&](const splash::Object& o) { return doc.fileExists(o.script->lua); });
        reportField("lua", mixed ? "mixed" : lua.empty() ? "None" : lua);
        const ImRect lr = row("llua", "File",
                              "The script, blocks or Lua, that runs for each of these objects. Click to pick one for "
                              "all of them, or drop one here.");
        nameRect("obj.lua", lr);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Lua), paths.back(), "lua", "obj.lua", lr, icon::fileCode,
                      found ? kind::script : color::warn,
                      mixed         ? "mixed"
                      : lua.empty() ? "None"
                                    : fileName(lua).c_str(),
                      nullptr, -1, paths))
            pickAsset(AssetSlot::Lua, paths.back(), 0, paths);
        sectionEnd(top);
    }

    // Components with a few plain numbers and switches.
    if (has(editor::ComponentKind::Interactable)) {
        top = y;
        compSection("s_interact", editor::ComponentKind::Interactable);
        num(
            "iradius", "Radius", "How close the player has to be.",
            [](const splash::Object& o) { return o.interactable->radius; }, "m", 0, 1000,
            [](splash::Object& ob, float v) { ob.interactable->radius = v; });
        toggleAll(
            "irepeat", "Repeatable", "Can be used more than once.",
            [](const splash::Object& o) { return o.interactable->repeatable; },
            [](splash::Object& ob, bool v) { ob.interactable->repeatable = v; });
        num(
            "icooldown", "Cooldown", "Wait before it can be used again, in frames (60 a second; 50 on PAL).",
            [](const splash::Object& o) { return float(o.interactable->cooldownFrames); }, "frames", 0, 65535,
            [](splash::Object& ob, float v) {
                ob.interactable->cooldownFrames =
                    static_cast<decltype(ob.interactable->cooldownFrames)>(std::lround(v));
            },
            0);
        num(
            "iangle", "Facing angle",
            "How far to either side of straight ahead the object can be and still count as faced.",
            [](const splash::Object& o) { return o.interactable->facingAngle; }, "deg", 0, 180,
            [](splash::Object& ob, float v) { ob.interactable->facingAngle = v; });
        sectionEnd(top);
    }
    if (has(editor::ComponentKind::Portal)) {
        top = y;
        compSection("s_portal", editor::ComponentKind::Portal);
        num(
            "pw", "Width", "The opening's width along each object's X axis, before scale.",
            [](const splash::Object& o) { return o.portal->width; }, "m", 0.01f, 1000,
            [](splash::Object& ob, float v) { ob.portal->width = v; });
        num(
            "ph", "Height", "The opening's height along each object's Y axis, before scale.",
            [](const splash::Object& o) { return o.portal->height; }, "m", 0.01f, 1000,
            [](splash::Object& ob, float v) { ob.portal->height = v; });
        sectionEnd(top);
    }
    if (has(editor::ComponentKind::Agent)) {
        top = y;
        compSection("s_agent", editor::ComponentKind::Agent);
        num(
            "agspeed", "Move speed", "How fast they walk, in metres per second.",
            [](const splash::Object& o) { return o.agent->moveSpeed; }, "m/s", 0, 100,
            [](splash::Object& ob, float v) { ob.agent->moveSpeed = v; });
        num(
            "agstop", "Stop distance", "How close to a waypoint or target counts as arrived.",
            [](const splash::Object& o) { return o.agent->stopDistance; }, "m", 0, 100,
            [](splash::Object& ob, float v) { ob.agent->stopDistance = v; });
        toggleAll(
            "agvision", "Vision", "Sees the player (or its target) inside its cone.",
            [](const splash::Object& o) { return o.agent->vision; },
            [](splash::Object& ob, bool v) { ob.agent->vision = v; });
        num(
            "agrange", "Vision range", "How far they see (a square around each agent). 0 sees nothing.",
            [](const splash::Object& o) { return o.agent->visionRange; }, "m", 0, 1000,
            [](splash::Object& ob, float v) { ob.agent->visionRange = v; });
        num(
            "agfov", "Field of view", "The whole cone, in degrees. 360 sees all around.",
            [](const splash::Object& o) { return o.agent->fov; }, "deg", 1, 360,
            [](splash::Object& ob, float v) { ob.agent->fov = v; });
        num(
            "aghear", "Hearing range", "How far they hear. 0 hears nothing.",
            [](const splash::Object& o) { return o.agent->hearingRange; }, "m", 0, 1000,
            [](splash::Object& ob, float v) { ob.agent->hearingRange = v; });
        num(
            "agalert", "Alert timeout", "Frames after it last sensed the target before onTargetLost runs.",
            [](const splash::Object& o) { return float(o.agent->alertTimeout); }, "frames", 0, 65535,
            [](splash::Object& ob, float v) { ob.agent->alertTimeout = int(std::lround(v)); }, 0);
        sectionEnd(top);
    }
    if (has(editor::ComponentKind::Path)) {
        top = y;
        compSection("s_path", editor::ComponentKind::Path);
        num(
            "pathspeed", "Speed", "How fast followers ride them, in metres per second.",
            [](const splash::Object& o) { return o.path->speed; }, "m/s", 0, 100,
            [](splash::Object& ob, float v) { ob.path->speed = v; });
        sectionEnd(top);
    }
    if (has(editor::ComponentKind::FollowPath)) {
        top = y;
        compSection("s_followpath", editor::ComponentKind::FollowPath);
        num(
            "followspeed", "Speed", "Metres per second; 0 rides at the path's own speed.",
            [](const splash::Object& o) { return o.followPath->speed; }, "m/s", 0, 100,
            [](splash::Object& ob, float v) { ob.followPath->speed = v; });
        num(
            "followoffset", "Start offset", "Where on the path each starts, 0 to 1.",
            [](const splash::Object& o) { return o.followPath->startOffset; }, "", 0, 1,
            [](splash::Object& ob, float v) { ob.followPath->startOffset = v; });
        toggleAll(
            "followface", "Face along", "Turns each object to face the way it rides (about Y only).",
            [](const splash::Object& o) { return o.followPath->faceAlong; },
            [](splash::Object& ob, bool v) { ob.followPath->faceAlong = v; });
        sectionEnd(top);
    }
    // Audio: the clip and how it is exported. Each keeps its own Name, what scripts play it by.
    if (has(editor::ComponentKind::Audio)) {
        const splash::AudioComponent& a = *prim.audio;
        top = y;
        compSection("s_audio", editor::ComponentKind::Audio);
        const bool mixed = !all([&](const splash::Object& o) { return o.audio->clip == a.clip; });
        const bool found = all([&](const splash::Object& o) { return doc.fileExists(o.audio->clip); });
        reportField("clip", mixed ? "mixed" : a.clip.empty() ? "None" : a.clip);
        const ImRect cr = row("lclip", "Clip",
                              "An audio file (WAV, AIFF, MP3, Ogg Vorbis or FLAC), converted to SPU ADPCM at export. "
                              "Click to pick one for "
                              "all of them; each keeps its Name.");
        nameRect("obj.clip", cr);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Clip), paths.back(), "clip", "obj.clip", cr, icon::music,
                      found ? kind::audio : color::warn,
                      mixed            ? "mixed"
                      : a.clip.empty() ? "None"
                                       : fileName(a.clip).c_str(),
                      nullptr, -1, paths))
            pickAsset(AssetSlot::Clip, paths.back(), 0, paths);
        num(
            "arate", "Sample rate",
            "The clips are resampled to this at export. Lower takes less sound RAM and sounds duller; 22050 is a good "
            "middle.",
            [](const splash::Object& o) { return float(o.audio->sampleRate); }, "Hz", 4000, 44100,
            [](splash::Object& ob, float v) { ob.audio->sampleRate = int(std::lround(v)); }, 0);
        toggleAll(
            "astart", "Play on start",
            "The clips play from their objects when the scene starts, and follow them. Turn Loop on for sounds that "
            "stay, like fires or machines.",
            [](const splash::Object& o) { return o.audio->playOnStart; },
            [](splash::Object& ob, bool v) { ob.audio->playOnStart = v; });
        toggleAll(
            "aloop", "Loop", "Plays again from the start when it ends, until stopped.",
            [](const splash::Object& o) { return o.audio->loop; },
            [](splash::Object& ob, bool v) { ob.audio->loop = v; });
        toggleAll(
            "atrim", "Trim silence",
            "Cuts the quiet part at the start of each file, so it plays the moment it is triggered.",
            [](const splash::Object& o) { return o.audio->trimLeadingSilence; },
            [](splash::Object& ob, bool v) { ob.audio->trimLeadingSilence = v; });
        const float most = splash::maxSoundDistance(doc.scene().settings.gteScaling);
        num(
            "anear", "Near", "Play on start and Audio.PlayAt are at full volume up to this distance from the camera.",
            [](const splash::Object& o) { return o.audio->nearDistance; }, "m", 0, splash::maxNear(most),
            [most](splash::Object& ob, float v) { splash::setNear(*ob.audio, v, most); });
        num(
            "afar", "Far",
            "Play on start and Audio.PlayAt are silent from this distance on, and get quieter from Near to here.",
            [](const splash::Object& o) { return o.audio->farDistance; }, "m", splash::kSoundGap,
            std::max(most, splash::kSoundGap), [](splash::Object& ob, float v) { splash::setFar(*ob.audio, v); });
        sectionEnd(top);
    }

    // Shared components edited one object at a time.
    {
        using K = editor::ComponentKind;
        const K handled[] = {K::Mesh,   K::Collider, K::Light, K::Script,     K::Interactable,
                             K::Portal, K::Agent,    K::Path,  K::FollowPath, K::Audio};
        std::string names;
        for (const editor::ComponentInfo& c : editor::components()) {
            if (std::find(std::begin(handled), std::end(handled), c.kind) != std::end(handled) || !has(c.kind))
                continue;
            names += (names.empty() ? "" : ", ") + std::string(c.label);
        }
        reportField("singleonly", names.empty() ? "-" : names);
        if (!names.empty()) {
            const std::string body = "They all have " + names + ". Select one object to edit " +
                                     (names.find(',') == std::string::npos ? "it." : "those.");
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const float h = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, body.c_str()).y;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::textDim, body.c_str(), nullptr, w);
            nameRect("obj.multisingle", ImRect(ImVec2(tx, y), ImVec2(tx + w, y + h)));
            y += h + space::md;
        }
    }
    if (const editor::ComponentClip* clip = copiedComponent(st)) {
        pasteButton(st, doc, paths, *clip, ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)));
        y += 34 + space::md;
    }
    ImGui::PopClipRect();
    scrollPanelBody(dl, r, top0, y + space::xl - (top0 - scroll), scroll);
}

}  // namespace mainscreen
