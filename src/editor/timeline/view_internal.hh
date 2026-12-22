#pragma once

// Helpers shared by the TimelinePanel files. Not part of the public API.

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

#include "editor/document.hh"
#include "editor/timeline.hh"
#include "editor/timeline_view.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui::timeline_detail {

using namespace theme;
using editor::KeyRef;
using editor::KeyValue;
using editor::SeqKind;
using editor::SeqRef;
using splash::TrackType;

constexpr float kHeaderH = 46, kRulerH = 26, kLaneH = 40, kKeyRowH = 46, kLabelW = 240, kDiamond = 6, kPad = 12;
// One wheel notch of zoom; the buttons take two.
constexpr float kZoomStep = 1.2f;
// A drag past the lanes' edge scrolls this many pixels a second, plus the gain per pixel out, up to the max.
constexpr float kAutoScrollBase = 240, kAutoScrollGain = 8, kAutoScrollMax = 2400;

ImU32 trackColor(TrackType t);
ImU32 withAlpha(ImU32 c, int a);
// `doc` names a key's room and Lua event.
std::string fmtValue(const editor::Document& doc, TrackType t, const KeyValue& v);
std::string fmtNum(float v);
extern const char* kInterpNames[];
int tickStep(float ppf);
void pushPopupStyle();
void popPopupStyle();
// Transport buttons drawn as shapes: 0 play, 1 pause, 2 back to start.
bool transport(const char* id, ImRect r, int shape, const char* tip, bool on = false);
void diamond(ImDrawList* dl, ImVec2 c, float s, ImU32 fill, ImU32 edge, float thick);

const ImU32 kAudioColor = rgb(0xf0b45a), kSkinColor = rgb(0x7fb2ff);

// One selectable thing in the lanes: a key, or an audio or skin event by index.
struct Item {
    enum Kind { Key, Audio, Skin } kind = Key;
    KeyRef key;
    int index = -1;
    bool operator==(const Item&) const = default;
};

std::vector<int>& eventsOf(editor::Selection& s, Item::Kind k);
bool selHas(const editor::Selection& s, const Item& it);
void selAdd(editor::Selection& s, const Item& it);
void selRemove(editor::Selection& s, const Item& it);
std::string skinLabel(const splash::SkinAnimEvent& e);

}  // namespace ui::timeline_detail
