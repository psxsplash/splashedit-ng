#pragma once

// Helpers shared by the ui_canvas model files. Not part of the public API.

#include <cstdint>
#include <string>
#include <vector>

#include "editor/document.hh"
#include "editor/ui_canvas.hh"
#include "scene.hh"

namespace editor::uic::detail {

constexpr int kMaxSize = 32767;

int clampi(int v, int lo, int hi);
int anchorPx(float a, int res);
bool stretched(const splash::UIElement& e, int axis);
uint8_t byteOf(float c);
std::string truncateBytes(const std::string& s, size_t bytes);
size_t utf16Units(const std::string& s);
bool sameElement(const splash::UIElement& a, const splash::UIElement& b);
bool sameCanvas(const splash::UICanvas& a, const splash::UICanvas& b);
void commit(Document& doc, std::vector<splash::UICanvas> after, Document::UiSelection sel, const std::string& key = {},
            const std::string* loading = nullptr, const std::vector<splash::UIFont>* fonts = nullptr);
bool sameFont(const splash::UIFont& a, const splash::UIFont& b);
bool validCanvas(const Document& doc, int c);
bool validElement(const Document& doc, int c, int e);
int splitNumbered(const std::string& name, std::string* base);
std::string hexOf(uint8_t r, uint8_t g, uint8_t b);

}  // namespace editor::uic::detail
