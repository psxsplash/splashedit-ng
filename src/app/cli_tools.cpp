// Entry helpers that run before the editor window exists.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

#include "app/internal.hh"
#include "editor/texture_preview.hh"

namespace app::detail {

// --dump-texture-preview <image> <4|8|16> <out.png> [--cutout]: writes the
// inspector's PS1 preview of an image and prints its numbers, no window
// (Texture.testTexturePreview in editor_tests compares it with the export).
int dumpTexturePreview(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: splashedit --dump-texture-preview <image> <4|8|16> <out.png> [--cutout]\n");
        return 2;
    }
    editor::TexturePreviewKey key;
    key.file = argv[2];
    int bpp = std::atoi(argv[3]);
    if (bpp != 4 && bpp != 8 && bpp != 16) {
        std::fprintf(stderr, "bit depth must be 4, 8 or 16\n");
        return 2;
    }
    key.depth = static_cast<splash::BitDepth>(bpp);
    key.cutout = argc > 5 && !std::strcmp(argv[5], "--cutout");
    editor::TexturePreview p = editor::makeTexturePreview(key);
    if (!p.error.empty() || !editor::saveTexturePreviewPng(p, argv[4])) {
        std::fprintf(stderr, "preview failed: %s\n", p.error.empty() ? "cannot write png" : p.error.c_str());
        return 1;
    }
    std::printf("preview %dx%d bpp=%d palette=%d used=%d colours=%d source_colours=%d deltaE=%.3f vram=%d ms=%.1f\n",
                p.width, p.height, bpp, p.paletteSize, p.paletteUsed, p.ps1Colors, p.sourceColors, p.deltaE, p.vramBytes,
                p.convertMs);
    return 0;
}

#ifdef _WIN32
// The editor is a windowed program, so it starts with no console. Output sent
// to a file or a pipe already reaches it; anything else goes to the console
// it was started from, if there is one.
void attachParentConsole() {
    auto open = [](DWORD id) {
        HANDLE h = GetStdHandle(id);
        return h && h != INVALID_HANDLE_VALUE;
    };
    const bool out = open(STD_OUTPUT_HANDLE), err = open(STD_ERROR_HANDLE);
    if ((out && err) || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
    FILE* f;
    if (!out) freopen_s(&f, "CONOUT$", "w", stdout);
    if (!err) freopen_s(&f, "CONOUT$", "w", stderr);
}
#endif

}  // namespace app::detail
