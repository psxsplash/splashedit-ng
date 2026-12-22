#pragma once

// Trigger boxes by name. psxsplash knows a Trigger box by its index
// (exportedTriggers): onTriggerEnter(index), Trigger.IsInside(index). When a
// script of the scene names TriggerBoxes, the export loads a generated Lua
// file before every script of the scene:
//
//     _G.TriggerBoxes = { Door = 0, ["Back yard"] = 1 }
//
// The name is the object's. Two boxes of one name: the first one has it.

#include <string>
#include <vector>

#include "luascan.hh"
#include "scene.hh"

namespace splash {

// The virtual path of the generated file (never on disk).
inline constexpr const char* kTriggerBoxesPath = "<triggers>/boxes.lua";

// How a script writes the box's index: TriggerBoxes.Door, or
// TriggerBoxes["Back yard"] when the name is not a Lua identifier.
std::string triggerBoxExpr(const std::string& name);

// The generated file's source; an empty table when there is no box, so a
// script that names one reads nil rather than failing.
std::string triggerBoxesLua(const std::vector<const FlatObject*>& triggers);

// The export warnings for the refs in `script`: a name no exported box has,
// and a name more than one has. Once per name.
std::vector<std::string> triggerBoxRefWarnings(const std::string& script, const std::vector<TriggerBoxRef>& refs,
                                               const std::vector<const FlatObject*>& triggers);

}  // namespace splash
