#include <algorithm>
#include <system_error>

#include "audio.hh"
#include "unity_import_internal.h"

namespace splash::unity {

namespace detail {

void Importer::convertObject(int idx, const std::string& parentPath, std::vector<Object>& into) {
    const UObj& u = m_objs[size_t(idx)];
    const std::string path = parentPath.empty() ? u.name : parentPath + "/" + u.name;
    for (const UComp& c : u.comps)
        if (c.classId == 114 && c.cls == "PSXCanvas") {
            // FindObjectsByType<PSXCanvas> skips inactive objects.
            if (!activeInHierarchy(idx))
                item(ReportItem::LeftOut, path, "inactive UI canvas: Unity does not export it either");
            else
                convertCanvas(idx, path, &into);
            return;
        }
    Object o;
    o.name = u.name;
    o.active = u.active;
    o.transform = u.t;
    const UComp *exp = nullptr, *mf = nullptr, *mr = nullptr;
    const UComp* skin = nullptr;
    std::vector<std::string> leftOut;
    for (const UComp& c : u.comps) {
        if (c.classId == 33)
            mf = &c;
        else if (c.classId == 23)
            mr = &c;
        else if (c.classId == 114 && c.cls == "PSXObjectExporter")
            exp = &c;
        else if (c.classId == 114 && c.cls == "PSXSkinnedObjectExporter") {
            if (!skin) skin = &c;
        } else if (c.classId == 137 && underSkinned(idx))
            continue;  // drawn through the PSXSkinnedObjectExporter
        else if (c.classId == 114 && c.cls == "PSXSceneExporter")
            continue;  // the scene's settings
        else if (c.classId == 108) {
            const YNode& b = *c.body;
            const int type = int(b["m_Type"].integer(2));
            if (type > 2) {
                leftOut.push_back("area Light");
                continue;
            }
            LightComponent l;
            l.kind = type == 0 ? LightKind::Spot : type == 1 ? LightKind::Directional : LightKind::Point;
            const auto col = colorOf(b["m_Color"]);
            l.color = {col[0], col[1], col[2]};
            l.intensity = float(b["m_Intensity"].num(1));
            l.range = float(b["m_Range"].num(10));
            l.spotAngle = float(b["m_SpotAngle"].num(30));
            l.innerSpotAngle = float(b["m_InnerSpotAngle"].num(0));
            l.enabled = b["m_Enabled"].flag(true);
            // Realtime (4) or Mixed (1) point lights are runtime lights (PSXPointLightExporter.IsRuntime).
            const long long mode = b["m_Lightmapping"].integer(4);
            l.runtime = l.kind == LightKind::Point && (mode == 4 || mode == 1);
            o.light = l;
        } else if (c.classId == 114 && c.cls == "PSXAudioClip") {
            const YNode& b = *c.body;
            AudioComponent a;
            a.clipName = b["ClipName"].str();
            a.sampleRate = int(b["SampleRate"].integer(22050));
            a.loop = b["Loop"].flag(false);
            a.defaultVolume = int(b["DefaultVolume"].integer(100));
            a.trimLeadingSilence = b["TrimLeadingSilence"].flag(false);
            const Ref r = refOf(b["Clip"]);
            const fs::path f = m_index.file(r.guid);
            std::error_code ec;
            if (r.null()) {
            } else if (f.empty() || !fs::is_regular_file(f, ec)) {
                item(ReportItem::Missing, path, "audio clip (guid " + r.guid + ") is not in the project");
            } else if (!isAudioFile(f)) {
                item(ReportItem::LeftOut, path,
                     "audio clip " + m_index.path(r.guid) + " is not a WAV, AIFF, MP3, Ogg Vorbis or FLAC file");
            } else {
                a.clip = copyAsset(f, "audio", nullptr);
            }
            o.audio = a;
        } else if (c.classId == 114 && (c.cls == "PSXSprite" || c.cls == "PSXTilemapRenderer")) {
            // FindObjectsByType skips inactive objects: their sheet or map is not exported.
            if (!activeInHierarchy(idx))
                item(ReportItem::LeftOut, path,
                     c.cls + " on an inactive object: Unity does not export its " +
                         (c.cls == "PSXSprite" ? "sheet" : "tilemap") + " either");
            else if (c.cls == "PSXSprite")
                sheetOf((*c.body)["sheet"], path);
            else
                tilemapOf(*c.body, path);
        } else if (c.classId == 114 && isUiClass(c.cls)) {
            item(ReportItem::LeftOut, path,
                 "UI element (" + c.cls + ") outside a canvas: Unity does not export it either");
        } else if (c.classId == 114 && c.cls.starts_with("PSX")) {
            item(ReportItem::Later, path, laterWhat(c.cls));
            reportAssetsIn(*c.body);
        } else if (c.classId == 114) {
            leftOut.push_back(c.cls.empty() ? std::string("a script whose class is unknown") : "script " + c.cls);
        } else {
            const char* n = builtinClassName(c.classId);
            leftOut.push_back(n ? std::string(n) : "Unity component #" + std::to_string(c.classId));
        }
    }
    // Unity skips a PSXObjectExporter on or under a PSXSkinnedObjectExporter.
    const bool covered = underSkinned(idx);
    if (skin) {
        skinnedObject(idx, *skin, path, o);
    } else if (exp && !covered) {
        const YNode& b = *exp->body;
        auto field = [&](const char* now, const char* before) -> const YNode& {
            const YNode* n = b.find(now);
            if (!n) n = b.find(before);
            static const YNode null;
            return n ? *n : null;
        };
        o.startActive = field("isActive", "IsActive").flag(true);
        std::optional<MeshComponent> mc = meshOf(u, mf, mr, path);
        if (mc) {
            const long long bpp = field("bitDepth", "BitDepth").integer(8);
            mc->bitDepth = bpp == 4 ? BitDepth::Bpp4 : bpp == 15 || bpp == 16 ? BitDepth::Bpp16 : BitDepth::Bpp8;
            const long long vc = b["vertexColorMode"].integer(0);
            mc->vertexColors = vc == 1   ? VertexColorMode::Flat
                               : vc == 2 ? VertexColorMode::Mesh
                                         : VertexColorMode::Baked;
            const YNode& fc = b["flatVertexColor"];
            if (!fc.isNull()) {
                const auto c = colorOf(fc, {128 / 255.f, 128 / 255.f, 128 / 255.f, 1});
                mc->flatColor = {uint8_t(std::lround(c[0] * 255)), uint8_t(std::lround(c[1] * 255)),
                                 uint8_t(std::lround(c[2] * 255))};
            }
            mc->smoothNormals = b["smoothNormals"].flag(true);
            const long long dl = b["dynamicLighting"].integer(0);
            mc->dynamicLighting = dl == 1   ? DynamicLighting::On
                                  : dl == 2 ? DynamicLighting::Off
                                  : dl == 3 ? DynamicLighting::Smooth
                                            : DynamicLighting::Auto;
            mc->uvOffsetMaterial = int(b["uvOffsetMaterial"].integer(0));
            o.mesh = std::move(mc);
        }
        const long long ct = field("collisionType", "collisionType").integer(0);
        const bool platform = b["isPlatform"].flag(false);
        if (ct != 0 || platform) {
            ColliderComponent cc;
            cc.kind = ct == 1 ? ColliderKind::Static : ct == 2 ? ColliderKind::Dynamic : ColliderKind::None;
            cc.platform = platform;
            o.collider = cc;
        }
        const std::string lua = luaOf(field("luaFile", "LuaFile"), path, "script");
        if (!lua.empty()) o.script = ScriptComponent{lua, {}};
    } else if (!covered && ((mf && !refOf((*mf->body)["m_Mesh"]).null()) || !u.modelMesh.empty())) {
        item(ReportItem::LeftOut, path,
             "has a mesh but no PSXObjectExporter, so Unity did not export it either; it is kept without its mesh");
    }
    if (!leftOut.empty()) {
        std::string list;
        for (const std::string& s : leftOut) list += (list.empty() ? "" : ", ") + s;
        item(ReportItem::LeftOut, path, list + " (no PS1 equivalent)");
    }
    ++m_report.objects;
    for (int ch : u.children) convertObject(ch, path, o.children);
    into.push_back(std::move(o));
}

void Importer::sceneSettings(const YNode& b, SceneSettings& st) {
    // Fields missing from the file take PSXSceneExporter's initialisers.
    st.gteScaling = float(b["GTEScaling"].num(100));
    st.sceneType = b["SceneType"].integer(0) == 1 ? SceneType::Interior : SceneType::Exterior;
    st.fog.enabled = b["FogEnabled"].flag(false);
    const auto fc = colorOf(b["FogColor"], {0.5f, 0.5f, 0.6f, 1});
    st.fog.color = {fc[0], fc[1], fc[2]};
    st.fog.density = int(b["FogDensity"].integer(5));
    st.networkId = b["SceneNetworkId"].str();
    st.streamWorld = b["StreamWorldGeometry"].flag(false);
    st.script = luaOf(b["SceneLuaFile"], "", "scene script");
    m_loading = refOf(b["LoadingScreenPrefab"]);  // converted once the scene's own canvases are in
    for (const char* what : {"Cutscenes", "Animations"}) {
        size_t n = 0;
        for (const YNode& c : b[what].seq) n += !refOf(c).null();
        if (n)
            item(ReportItem::Later, "",
                 std::to_string(n) + " " +
                     (std::string(what) == "Cutscenes" ? (n == 1 ? "cutscene" : "cutscenes")
                                                       : (n == 1 ? "animation" : "animations")) +
                     " not imported yet");
    }
}

Scene Importer::convert(const fs::path& sceneFile, const std::string& sceneName) {
    m_scene = sceneName;
    m_objs.clear();
    m_sceneAssetsReported.clear();
    m_fonts.clear();
    m_sheets.clear();
    m_sheetCells.clear();
    m_tilemapSeen = false;
    m_loading = {};
    Scene scene;
    m_out = &scene;
    std::vector<YDoc>& docs = keep(parseYaml(readText(sceneFile)));
    Unit u = buildUnit(docs, 0);
    // The scene exporter: its settings; its object goes when it holds nothing else.
    const UComp* exporter = nullptr;
    int exporterObj = -1;
    for (size_t i = 0; i < m_objs.size(); ++i)
        for (const UComp& c : m_objs[i].comps)
            if (c.classId == 114 && c.cls == "PSXSceneExporter") {
                if (!exporter) {
                    exporter = &c;
                    exporterObj = int(i);
                } else {
                    item(ReportItem::LeftOut, m_objs[i].name,
                         "a second PSXSceneExporter; the first one's settings are used");
                }
            }
    if (exporter)
        sceneSettings(*exporter->body, scene.settings);
    else
        item(ReportItem::Changed, "", "the scene has no PSXSceneExporter; it gets the default scene settings");
    if (m_psxData) scene.settings.memCard = m_memCard;
    for (int r : u.roots) {
        if (r == exporterObj && m_objs[size_t(r)].children.empty() && m_objs[size_t(r)].comps.size() == 1) continue;
        convertObject(r, "", scene.objects);
    }
    if (!m_loading.null()) loadingScreen(m_loading);
    m_out = nullptr;
    return scene;
}

void Importer::readPsxData() {
    std::error_code ec;
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(m_unity / "Assets", fs::directory_options::skip_permission_denied, ec),
         end;
         it != end; it.increment(ec)) {
        if (ec) break;
        if (it->path().extension() != ".asset" || !it->is_regular_file(ec)) continue;
        const std::string t = readText(it->path());
        if (t.find("b6e1524fb8b4b754e965d03e634658e6") != std::string::npos ||
            t.find("RuntimeCode.PSXData\n") != std::string::npos)
            found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    if (found.empty()) return;
    m_psxData = true;
    const std::string saved = m_scene;
    m_scene.clear();
    if (found.size() > 1)
        item(ReportItem::Changed, "",
             "several PSXData assets; " + generic(found[0].lexically_relative(m_unity)) + " is used");
    for (const YDoc& d : parsedFile(found[0])) {
        if (d.classId != 114) continue;
        const YNode& b = d.body;
        m_memCard.enabled = b["MemCardEnabled"].flag(false);
        if (const YNode* n = b.find("MemCardRegion")) m_memCard.region = n->str();
        if (const YNode* n = b.find("MemCardProduct")) m_memCard.product = n->str();
        if (const YNode* n = b.find("MemCardTitle")) m_memCard.title = n->str();
        for (const YNode& icon : b["MemCardIcons"].seq) {
            const std::string t = textureOf(refOf(icon), "PSXData");
            if (!t.empty()) m_memCard.icons.push_back(t);
        }
        for (const YNode& a : b["ProhibitedAreas"].seq)
            m_areas.push_back(clampVramArea({int(a["X"].integer()), int(a["Y"].integer()), int(a["Width"].integer(1)),
                                             int(a["Height"].integer(1))}));
        if (b["OutputResolution"]["x"].num(320) != 320 || b["OutputResolution"]["y"].num(240) != 240)
            item(ReportItem::LeftOut, "PSXData", "the output resolution: psxsplash always draws 320x240");
        break;
    }
    m_scene = saved;
}

void Importer::finish(bool cdTracksGiven) {
    m_scene.clear();
    if (cdTracksGiven) return;
    for (const std::string& rel : m_luaFiles)
        if (readText(m_dest / fromUtf8(rel)).find("PlayCDDA") != std::string::npos) {
            item(ReportItem::Later, "",
                 "CD music: " + rel +
                     " plays CD tracks, and Unity keeps its CD music list in the editor's preferences, "
                     "not in the project; give the tracks to the import (--cd-track) or add them under the Disc "
                     "settings");
            break;
        }
}

}  // namespace detail

}  // namespace splash::unity
