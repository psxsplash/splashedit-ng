#pragma once

// The scene's named Lua events (Scene::timelineEvents): a Lua event key in a
// cutscene or an animation holds an event id, and the scene script's
// onTimelineEvent(id, arg) receives it. The export gives scripts the names as
// constants: a generated Lua file, loaded before every other script (as the
// strings library is), sets
//
//     _G.TimelineEvents = { Door = 1, Alarm = 2 }
//
// so a script compares `id == TimelineEvents.Door`.

#include <string>
#include <vector>

#include "luascan.hh"
#include "scene.hh"

namespace splash {

// The virtual path of the generated file (never on disk).
inline constexpr const char* kTimelineEventsPath = "<timeline>/events.lua";

// True for a Lua identifier that is not a keyword.
bool isLuaName(const std::string& s);

// Export errors for the list: a name that is not a Lua identifier, two events
// with one name or one id, an id outside -32768..32767.
std::vector<std::string> timelineEventProblems(const std::vector<TimelineEvent>& events);

// The generated file's source; empty when the scene names no event.
std::string timelineEventsLua(const std::vector<TimelineEvent>& events);

// The export warnings for the TimelineEvents names `script` uses that the
// scene does not have (nil on the console), one per name.
std::vector<std::string> timelineEventRefWarnings(const std::string& script, const std::vector<TableRef>& refs,
                                                  const std::vector<TimelineEvent>& events);

// The event with this id, or nullptr.
const TimelineEvent* findTimelineEvent(const std::vector<TimelineEvent>& events, int id);

// The id a new event gets: one past the largest, 1 for the first.
int nextTimelineEventId(const std::vector<TimelineEvent>& events);

}  // namespace splash
