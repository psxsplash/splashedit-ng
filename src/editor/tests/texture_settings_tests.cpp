#include <stb_image_write.h>

#include "editor/texture_settings.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace {

namespace fs = std::filesystem;

constexpr splash::TextureKey kMagenta{255, 0, 255};

void put(const fs::path& f, const std::string& text) { std::ofstream(f, std::ios::binary) << text; }

// 16 x 16 without alpha: a magenta frame, in it black, one near magenta (#fe00ff) and eight greens.
void putKeyed(const fs::path& f) {
    std::vector<uint8_t> px(16 * 16 * 3);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            uint8_t* p = &px[size_t(y * 16 + x) * 3];
            if (x == 0 || y == 0 || x == 15 || y == 15)
                p[0] = 255, p[2] = 255;
            else if (x == 1 && y == 1)
                p[0] = 254, p[2] = 255;
            else if (y > 1)
                p[1] = uint8_t(80 + (x % 8) * 20);
        }
    CHECK(stbi_write_png(f.string().c_str(), 16, 16, 3, px.data(), 16 * 3) != 0);
}

// The VRAM word of a texel, (0, 0) at the top left.
uint16_t wordAt(const splash::PsxTexture& t, int x, int y) {
    if (t.bitDepth == splash::BitDepth::Bpp16) return t.word(x, y);
    const int per = t.bitDepth == splash::BitDepth::Bpp8 ? 2 : 4, bits = 16 / per;
    return t.palette[(t.word(x / per, y) >> ((x % per) * bits)) & ((1 << bits) - 1)];
}

std::string errorOf(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

}  // namespace

void testTextureKeyConversion() {
    const fs::path dir = g_outDir / "texturekey";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const fs::path image = dir / "tree.png", file = splash::textureSettingsPath(image);
    putKeyed(image);
    CHECK(file == dir / "tree.png.texture.json");
    CHECK(!splash::hasCutoutTexels(splash::loadImage(image)));

    splash::TextureSettings s;
    s.transparent = kMagenta;
    CHECK(splash::textureSettingsJson(s) == "{\n  \"version\": 1,\n  \"transparent\": \"#ff00ff\"\n}\n");
    put(file, splash::textureSettingsJson(s));
    CHECK(splash::loadTextureSettings(image).transparent == kMagenta);
    const splash::Image img = splash::loadImage(image);
    CHECK(splash::hasCutoutTexels(img));
    for (splash::BitDepth depth : {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8, splash::BitDepth::Bpp16}) {
        const splash::PsxTexture t = splash::convertTexture(img, depth, splash::hasCutoutTexels(img));
        int holes = 0, wrong = 0;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const bool frame = x == 0 || y == 0 || x == 15 || y == 15;
                holes += wordAt(t, x, y) == 0;
                wrong += frame != (wordAt(t, x, y) == 0);
            }
        CHECK(holes == 60 && wrong == 0);
        CHECK(wordAt(t, 2, 1) == 0x8000);                              // real black
        CHECK(wordAt(t, 1, 1) == splash::packVram(31, 0, 31, false));  // one step off the key
    }

    // The export does the same, and a file it cannot use stops it by name.
    splash::Scene scene;
    splash::Object o = named("Tree");
    o.mesh.emplace().mesh = "q.mesh";
    o.mesh->bitDepth = splash::BitDepth::Bpp16;
    o.mesh->materials.push_back({"tree.png", {1, 1, 1, 1}, {}});
    scene.objects.push_back(o);
    splash::Mesh q;
    q.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    q.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    q.uv = {{0, 0}, {1, 0}, {0, 1}};
    q.submeshes = {{0, 1, 2}};
    splash::saveMesh(q, dir / "q.mesh");
    fs::create_directories(dir / "out");
    splash::ExportResult r = splash::exportSplashpack(scene, dir, dir / "out" / "scene.splashpack");
    CHECK(r.ok() && r.stats.textures.size() == 1 && r.stats.textures[0].cutout);
    for (const char* bad : {"{", "[]", R"({"transparent": "#ff00ff"})", R"({"version": 1, "transparent": "magenta"})",
                            R"({"version": 1, "transparent": "#ff00f"})", R"({"version": 1, "transparent": 5})"}) {
        put(file, bad);
        CHECK(errorOf([&] { splash::loadImage(image); }).find("tree.png.texture.json: ") != std::string::npos);
    }
    r = splash::exportSplashpack(scene, dir, dir / "out" / "scene.splashpack");
    bool said = false;
    for (const std::string& e : r.errors) said |= e.find("tree.png.texture.json") != std::string::npos;
    CHECK(!r.ok() && said);
    put(file, R"({"version": 1, "transparent": "#FE00FF"})");
    CHECK(splash::loadTextureSettings(image).transparent == (splash::TextureKey{254, 0, 255}));
}

void testTextureKeyUndo() {
    const fs::path dir = g_outDir / "texturekeyundo";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const fs::path file = dir / "tree.png.texture.json";
    putKeyed(dir / "tree.png");
    splash::Scene scene;
    splash::Object o = named("Tree");
    o.mesh.emplace().materials.push_back({"tree.png", {1, 1, 1, 1}, {}});
    scene.objects.push_back(o);
    editor::Document doc;
    doc.reset(scene, dir, "game");
    CHECK(!editor::textureSettings(doc, "tree.png").exists && !doc.texture("tree.png")->holes);

    // Every step has the document and the caches keyed on assetsId() load the image again.
    unsigned assets = doc.assetsId();
    auto reloaded = [&](bool holes) {
        const bool moved = doc.assetsId() != assets;
        assets = doc.assetsId();
        return moved && doc.texture("tree.png")->holes == holes;
    };
    CHECK(editor::setTextureKey(doc, "tree.png", kMagenta) && doc.historySize() == 1 && reloaded(true));
    CHECK(editor::textureSettings(doc, "tree.png").settings.transparent == kMagenta);
    CHECK(editor::setTextureKey(doc, "tree.png", kMagenta) && doc.historySize() == 1);  // no change, no step
    CHECK(editor::setTextureKey(doc, "tree.png", splash::TextureKey{1, 2, 3}) && reloaded(false));
    CHECK(doc.undo() && reloaded(true));
    CHECK(editor::textureSettings(doc, "tree.png").settings.transparent == kMagenta);
    CHECK(editor::setTextureKey(doc, "tree.png", std::nullopt) && !fs::exists(file) && reloaded(false));
    CHECK(doc.undo() && fs::exists(file) && reloaded(true));
    CHECK(doc.undo() && !fs::exists(file) && reloaded(false));
    CHECK(doc.redo() && fs::exists(file) && reloaded(true));

    // The preview converts again for another text of the file.
    editor::TexturePreviewKey key{dir / "tree.png", splash::BitDepth::Bpp8, true};
    key.settings = editor::textureSettings(doc, "tree.png").text;
    const editor::TexturePreview p = editor::makeTexturePreview(key);
    CHECK(p.error.empty() && p.ps1[3] == 0 && p.ps1[(1 * 16 + 2) * 4 + 3] == 255);
    CHECK(key != (editor::TexturePreviewKey{dir / "tree.png", splash::BitDepth::Bpp8, true}));

    // A broken file reads as no colour, with its error; None removes it, undo puts it back.
    put(file, "{");
    doc.refreshAssets({"tree.png"});
    CHECK(!editor::textureSettings(doc, "tree.png").error.empty() &&
          doc.texture("tree.png")->status == editor::AssetStatus::Unreadable);
    CHECK(editor::setTextureKey(doc, "tree.png", std::nullopt) && !fs::exists(file) &&
          doc.texture("tree.png")->status == editor::AssetStatus::Ok);
    CHECK(doc.undo() && fs::exists(file));
}

// The Project panel: not listed, and along with the image in a rename, a move, a delete and their undo.
void testTextureKeyMoves() {
    const fs::path dir = g_outDir / "texturekeymoves";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "textures");
    fs::create_directories(dir / "art");
    const std::string text = "{\"version\": 1, \"transparent\": \"#ff00ff\"}";
    putKeyed(dir / "textures/tree.png");
    put(dir / "textures/tree.png.texture.json", text);
    put(dir / "textures/gone.png.texture.json", text);
    splash::Scene scene;
    splash::Object o = named("Tree");
    o.mesh.emplace().materials.push_back({"textures/tree.png", {1, 1, 1, 1}, {}});
    scene.objects.push_back(o);
    splash::saveScene(scene, dir / "game.scene");
    editor::Document doc;
    doc.reset(scene, dir, "game");
    editor::AssetIndex index;
    editor::AssetReferences refs;
    unsigned rev = 0;
    auto run = [&](const editor::AssetPlan& plan) {
        CHECK(plan.error.empty());
        const editor::AssetOp op = editor::applyAssetPlan(doc, index, "game.scene", plan);
        CHECK(op.error.empty());
        index.scan(dir);
        refs.update(index, doc.scene(), "game.scene", ++rev);
    };
    index.scan(dir);
    refs.update(index, doc.scene(), "game.scene", ++rev);
    CHECK(!index.find("textures/tree.png.texture.json"));
    CHECK(index.find("textures/gone.png.texture.json"));  // its image is not there
    const auto listedAt = index.find("textures/tree.png")->settingsTime;
    CHECK(listedAt != fs::file_time_type{});

    auto at = [&](const std::string& image) {
        return fs::exists(dir / image) && fs::exists(dir / (image + ".texture.json"));
    };
    auto away = [&](const std::string& image) {
        return !fs::exists(dir / image) && !fs::exists(dir / (image + ".texture.json"));
    };
    run(editor::planRename(index, refs, "textures/tree.png", "oak", "game.scene"));
    CHECK(at("textures/oak.png") && away("textures/tree.png") && doc.texture("textures/oak.png")->holes);
    run(editor::planMove(index, refs, "textures/oak.png", "art", "game.scene"));
    CHECK(at("art/oak.png") && away("textures/oak.png") && doc.texture("art/oak.png")->holes);
    CHECK(doc.undo() && at("textures/oak.png") && away("art/oak.png"));
    CHECK(doc.undo() && at("textures/tree.png") && away("textures/oak.png"));

    doc.edit({0}, [](splash::Object& ob) { ob.mesh->materials[0].texture.clear(); });
    index.scan(dir);
    refs.update(index, doc.scene(), "game.scene", ++rev);
    CHECK(editor::deletionSet(index, "textures/tree.png").size() == 2);
    run(editor::planDelete(index, refs, "textures/tree.png", "game.scene"));
    CHECK(away("textures/tree.png") && at(".trash/1/textures/tree.png"));
    CHECK(doc.undo() && at("textures/tree.png") && !fs::exists(dir / ".trash/1"));
    fs::remove(dir / "textures/tree.png.texture.json");
    CHECK(index.scan(dir) && index.find("textures/tree.png")->settingsTime == fs::file_time_type{});
}

TEST(TextureSettings, testTextureKeyConversion) { testTextureKeyConversion(); }
TEST(TextureSettings, testTextureKeyUndo) { testTextureKeyUndo(); }
TEST(TextureSettings, testTextureKeyMoves) { testTextureKeyMoves(); }
