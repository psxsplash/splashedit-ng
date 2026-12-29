#include <algorithm>

#include "blocks.hh"
#include "blocks/internal.hh"

namespace splash {

using namespace blocks_detail;

namespace blocks_detail {

using K = BlockKind;
using F = BlockField;

const std::vector<BlockSpec> kCatalogue = {
    // Hats, in the order their functions come out.
    {"on_create", K::Hat, "when created", 0, 0, F::None, "Events",
     "Runs the blocks under it once, after the scene has loaded, for this object."},
    {"on_update", K::Hat, "every frame", 0, 0, F::None, "Events",
     "Runs the blocks under it once every frame, for this object."},
    {"on_touch_player", K::Hat, "when the player touches me", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player collides with this object."},
    {"on_interact", K::Hat, "when the player interacts", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player interacts with this object."},
    {"on_interact_enter", K::Hat, "when the player comes in range", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player comes within this object's Interactable radius, whichever way they "
     "face."},
    {"on_interact_exit", K::Hat, "when the player goes out of range", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player leaves this object's Interactable radius, or the object is switched off "
     "with them in it."},
    {"on_collision", K::Hat, "when this hits something", 0, 0, F::None, "Events",
     "Runs the blocks under it when this object's Hit box starts to touch an object in a group it hits."},
    {"on_collision_end", K::Hat, "when this stops touching it", 0, 0, F::None, "Events",
     "Runs the blocks under it when this object's Hit box no longer touches an object it hit, or that object is "
     "switched off."},
    {"on_leave_walkable", K::Hat, "when this leaves the walkable floor", 0, 0, F::None, "Events",
     "Runs the blocks under it when this object moves to where no walkable floor is under it, as at a wall or a "
     "ledge."},
    {"on_button_press", K::Hat, "when %f is pressed by %p", 0, 0, F::Button, "Events",
     "Runs the blocks under it when the chosen button is pressed, by any player or only the chosen one (1 to 8)."},
    {"on_button_release", K::Hat, "when %f is released by %p", 0, 0, F::Button, "Events",
     "Runs the blocks under it when the chosen button is let go, by any player or only the chosen one (1 to 8)."},
    {"on_enable", K::Hat, "when enabled", 0, 0, F::None, "Events",
     "Runs the blocks under it when this object is switched on."},
    {"on_disable", K::Hat, "when disabled", 0, 0, F::None, "Events",
     "Runs the blocks under it when this object is switched off."},
    {"on_scene_start", K::Hat, "when the scene starts", 0, 0, F::None, "Events",
     "Runs the blocks under it once, after every object in the scene has been created."},
    {"on_trigger_enter", K::Hat, "when the player enters the trigger", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player enters this trigger's box."},
    {"on_trigger_exit", K::Hat, "when the player leaves the trigger", 0, 0, F::None, "Events",
     "Runs the blocks under it when the player leaves this trigger's box."},
    {"on_timeline_event", K::Hat, "when timeline event %f fires", 0, 0, F::Event, "Events",
     "In the scene's script: runs the blocks under it when a cutscene or an animation reaches a key of the chosen Lua "
     "event."},
    // Statements and C blocks.
    {"set_var", K::Statement, "set %f to %1", 1, 0, F::Variable, "Variables", "Sets the variable to the value."},
    {"change_var", K::Statement, "change %f by %1", 1, 0, F::Variable, "Variables",
     "Adds the value to the variable; a negative number takes it away."},
    {"wait", K::Statement, "wait %1 seconds", 1, 0, F::None, "Control",
     "Pauses this event's blocks for that many seconds while the game runs on; the event is ignored until they finish, "
     "and a hidden object's blocks stay paused."},
    {"if", K::CBlock, "if %1 then", 1, 1, F::None, "Control",
     "Runs the blocks inside only when the condition is true."},
    {"if_else", K::CBlock, "if %1 then|else", 1, 2, F::None, "Control",
     "Runs the first blocks inside when the condition is true, the second when it is false."},
    {"repeat", K::CBlock, "repeat %1 times", 1, 1, F::None, "Control",
     "Runs the blocks inside the given number of times."},
    {"while", K::CBlock, "while %1", 1, 1, F::None, "Control",
     "Runs the blocks inside again and again for as long as the condition is true, checking it before each time."},
    {"repeat_until", K::CBlock, "repeat until %1", 1, 1, F::None, "Control",
     "Runs the blocks inside again and again until the condition is true, checking it before each time."},
    {"wait_until", K::Statement, "wait until %1", 1, 0, F::None, "Control",
     "Pauses this event's blocks until the condition is true, checking it once a frame; the event is ignored until "
     "they finish."},
    {"stop", K::Statement, "stop this script", 0, 0, F::None, "Control",
     "Ends this event here: the blocks after it in the event do not run this time."},
    {"show", K::Statement, "show %f", 0, 0, F::Object, "Objects", "Switches the object on (makes it active)."},
    {"hide", K::Statement, "hide %f", 0, 0, F::Object, "Objects", "Switches the object off (makes it inactive)."},
    {"move_by", K::Statement, "move %f by %1 %2 %3", 3, 0, F::Object, "Objects",
     "Moves the object by the x, y and z amounts from where it is now, in game units (scene metres divided by the "
     "scene's GTE scaling)."},
    {"go_to", K::Statement, "move %f to %1 %2 %3", 3, 0, F::Object, "Objects",
     "Puts the object at the x, y and z position, in game units (scene metres divided by the scene's GTE scaling)."},
    {"light_on", K::Statement, "turn light %f on", 0, 0, F::Light, "Objects",
     "Switches the chosen light on; only point lights lit on the console (runtime lights) can be switched, and the "
     "list offers those."},
    {"light_off", K::Statement, "turn light %f off", 0, 0, F::Light, "Objects",
     "Switches the chosen light off; only point lights lit on the console (runtime lights) can be switched, and the "
     "list offers those."},
    {"particles_play", K::Statement, "start particles %f", 0, 0, F::Emitter, "Objects",
     "Starts the chosen particle emitter from the beginning: its burst at once, then its rate (a one-shot emitter for "
     "its duration)."},
    {"particles_stop", K::Statement, "stop particles %f", 0, 0, F::Emitter, "Objects",
     "Stops the chosen particle emitter spawning; the particles already out finish their lives."},
    {"particles_burst", K::Statement, "burst %1 particles from %f", 1, 0, F::Emitter, "Objects",
     "Spawns that many particles from the chosen emitter at once, playing or not, as many as its pool has room for."},
    {"path_start", K::Statement, "start path %f", 0, 0, F::Object, "Paths",
     "Starts the chosen path's followers (or the path a chosen follower rides); it does nothing while they run."},
    {"path_stop", K::Statement, "stop path %f", 0, 0, F::Object, "Paths",
     "Stops the chosen path's followers where they are; starting again sends animated followers back to their start."},
    {"path_set_progress", K::Statement, "set progress of path %f to %1 percent", 1, 0, F::Object, "Paths",
     "Puts the agents riding the chosen path (or the chosen agent) that far along it, in percent; followers moved by "
     "animation cannot jump and carry on."},
    {"camera_ride", K::Statement, "camera rides path %f", 0, 0, F::Object, "Paths",
     "Takes the camera off the player and moves it along the chosen path, looking the way it goes."},
    {"camera_stop_ride", K::Statement, "camera stops riding", 0, 0, F::None, "Paths",
     "Gives the camera back to the player."},
    {"remember", K::Statement, "remember %1 as %f", 1, 0, F::Key, "Variables",
     "Keeps a whole number under the name, across scene loads until the console is reset; it is not written to the "
     "memory card, and the game keeps at most 16 names."},
    {"play_sound", K::Statement, "play sound %f", 0, 0, F::Sound, "Sound and scenes", "Plays the chosen sound clip."},
    {"play_cutscene", K::Statement, "play cutscene %f", 0, 0, F::Cutscene, "Sound and scenes",
     "Plays the chosen cutscene."},
    {"load_scene", K::Statement, "load scene %1", 1, 0, F::None, "Sound and scenes",
     "Loads the scene with that number; scene 0 is the one the game starts in."},
    {"play_cdda", K::Statement, "play CD track %1 looping %f", 1, 0, F::Bool, "Sound and scenes",
     "Plays that audio track of the game's disc (track 1 is the data, so music starts at 2); looping true plays it "
     "again each time it ends."},
    {"stop_cdda", K::Statement, "stop CD music", 0, 0, F::None, "Sound and scenes",
     "Stops the CD audio track that is playing."},
    {"log", K::Statement, "log %1", 1, 0, F::None, "Debug", "Writes the value to the debug log."},
    {"set_language", K::Statement, "set language to %1", 1, 0, F::None, "Text",
     "Shows the game's texts in that language, a language id (\"fr\") or its number (1 is the first); the scene's "
     "keyed UI texts change at once, and the language stays across scene loads."},
    {"save_language", K::Statement, "save language to card", 0, 0, F::None, "Text",
     "Saves the language to the memory card in port 1, for the next time the game starts (with Remember language on "
     "memory card in the strings window); the game waits a few seconds while it writes."},
    {"set_ui_text", K::Statement, "set UI text of %f to %1", 1, 0, F::UiText, "Text",
     "Changes what the chosen UI text element shows to the value."},
    {"fade_out", K::Statement, "fade screen to %f over %1 frames", 1, 0, F::Color, "Screen",
     "Fades the whole screen, text included, to the colour over that many frames (30 a second); it stays that colour "
     "until a fade in."},
    {"fade_in", K::Statement, "fade screen in over %1 frames", 1, 0, F::None, "Screen",
     "Fades back from the fade colour to the picture over that many frames (30 a second)."},
    {"flash", K::Statement, "flash screen %f for %1 frames", 1, 0, F::Color, "Screen",
     "Lights the whole screen up with the colour and lets it die away over that many frames (30 a second)."},
    {"shake", K::Statement, "shake screen by %1 for %2 frames", 2, 0, F::None, "Screen",
     "Shakes the 3D view by up to that many pixels (0 to 64), dying away over that many frames; the camera itself "
     "stays put."},
    {"letterbox", K::Statement, "letterbox %1 pixels over %2 frames", 2, 0, F::None, "Screen",
     "Slides black bars that many pixels tall over the top and bottom of the 3D view; 0 pixels takes them away."},
    {"trail_on", K::Statement, "turn motion trail on", 0, 0, F::None, "Screen",
     "Blends each frame half and half with the one before, so moving things leave a trail."},
    {"trail_off", K::Statement, "turn motion trail off", 0, 0, F::None, "Screen", "Stops the motion trail."},
    // Reporters.
    {"number", K::Reporter, "%f", 0, 0, F::Number, "Operators",
     "A number: whole numbers, or decimals from -524288 to 524287 with up to 9 places."},
    {"text", K::Reporter, "%f", 0, 0, F::Text, "Operators", "A piece of text, exactly as typed."},
    {"bool", K::Boolean, "%f", 0, 0, F::Bool, "Operators", "True or false."},
    {"var", K::Reporter, "%f", 0, 0, F::Variable, "Variables", "The variable's value."},
    {"remembered", K::Reporter, "remembered %f", 0, 0, F::Key, "Variables",
     "The whole number last remembered under the name, in this or an earlier scene; 0 when nothing was."},
    {"add", K::Reporter, "%1 + %2", 2, 0, F::None, "Operators", "The first number plus the second."},
    {"sub", K::Reporter, "%1 - %2", 2, 0, F::None, "Operators", "The first number minus the second."},
    {"mul", K::Reporter, "%1 * %2", 2, 0, F::None, "Operators", "The first number times the second."},
    {"div", K::Reporter, "%1 / %2", 2, 0, F::None, "Operators", "The first number divided by the second."},
    {"mod", K::Reporter, "%1 mod %2", 2, 0, F::None, "Operators",
     "The remainder of the first number divided by the second."},
    {"random", K::Reporter, "pick random %1 to %2", 2, 0, F::None, "Operators",
     "A random whole number from the first number to the second, both included."},
    {"join", K::Reporter, "join %1 %2", 2, 0, F::None, "Operators", "The two values joined into one piece of text."},
    {"eq", K::Boolean, "%1 = %2", 2, 0, F::None, "Operators", "True when the two values are equal."},
    {"lt", K::Boolean, "%1 < %2", 2, 0, F::None, "Operators", "True when the first value is less than the second."},
    {"gt", K::Boolean, "%1 > %2", 2, 0, F::None, "Operators", "True when the first value is greater than the second."},
    {"and", K::Boolean, "%1 and %2", 2, 0, F::None, "Operators", "True when both conditions are true."},
    {"or", K::Boolean, "%1 or %2", 2, 0, F::None, "Operators", "True when either condition is true."},
    {"not", K::Boolean, "not %1", 1, 0, F::None, "Operators", "True when the condition is false."},
    {"button_held", K::Boolean, "%f held by player %p?", 0, 0, F::Button, "Input",
     "True while the player (1 and 2 are ports 1 and 2, 3 to 8 multitap slots) holds the chosen button down."},
    {"button_pressed", K::Boolean, "%f pressed by player %p?", 0, 0, F::Button, "Controllers",
     "True only on the frame the player presses the chosen button."},
    {"button_released", K::Boolean, "%f released by player %p?", 0, 0, F::Button, "Controllers",
     "True only on the frame the player lets go of the chosen button."},
    {"mouse_x", K::Reporter, "mouse x motion of player %p", 0, 0, F::None, "Controllers",
     "How far the player's mouse moved right since the last frame, in the mouse's own counts (left is negative); 0 "
     "without a mouse."},
    {"mouse_y", K::Reporter, "mouse y motion of player %p", 0, 0, F::None, "Controllers",
     "How far the player's mouse moved down since the last frame, in the mouse's own counts (up is negative); 0 "
     "without a mouse."},
    {"stick", K::Reporter, "stick %f of player %p", 0, 0, F::Stick, "Controllers",
     "Where the player's analog stick points on that axis, about -1 to 1; a digital pad's D-pad stands in for the left "
     "stick."},
    {"device_is", K::Boolean, "device of player %p is %f?", 0, 0, F::Device, "Controllers",
     "True when the player has that kind of controller plugged in: a digital pad, an analog pad, a mouse, or none."},
    {"screen_fading", K::Boolean, "screen is fading?", 0, 0, F::None, "Screen",
     "True while a fade out or fade in is still going (not while the screen just stays faded)."},
    {"frame_count", K::Reporter, "frame count", 0, 0, F::None, "Debug", "How many frames the game has counted so far."},
    {"my_name", K::Reporter, "my name", 0, 0, F::None, "Objects", "The name of the object this script is on."},
    {"event_number", K::Reporter, "event's number", 0, 0, F::None, "Sound and scenes",
     "Under a timeline event: the number on the key that fired it (its ARG in the Timeline)."},
    {"in_trigger", K::Boolean, "player in trigger %f?", 0, 0, F::Trigger, "Objects",
     "True while the player is in the chosen trigger box and it is on."},
    {"trigger_on", K::Statement, "turn trigger %f on", 0, 0, F::Trigger, "Objects",
     "Switches the chosen trigger box on; with the player already in it, its enter event runs."},
    {"trigger_off", K::Statement, "turn trigger %f off", 0, 0, F::Trigger, "Objects",
     "Switches the chosen trigger box off, its reverb too: no more enter or leave events, but one leave event now if "
     "the player is in it."},
    {"in_range", K::Boolean, "player in range of %f?", 0, 0, F::Object, "Objects",
     "True while the player is within the object's Interactable radius, whichever way they face."},
    {"path_progress", K::Reporter, "progress of path %f", 0, 0, F::Object, "Paths",
     "How far along its path the chosen path's riders (or the chosen follower) are, in percent: 0 at the start, 100 at "
     "the end."},
    {"path_running", K::Boolean, "path %f running?", 0, 0, F::Object, "Paths",
     "True while the chosen path's followers (or the chosen follower) are riding."},
    {"text_for_key", K::Reporter, "text for key %f", 0, 0, F::StringKey, "Text",
     "The text of the chosen key of the string table in the language the game shows; the key itself when it has none."},
    {"language", K::Reporter, "language", 0, 0, F::None, "Text", "The id of the language the game shows (\"en\")."},
    {"position_x", K::Reporter, "x position of %f", 0, 0, F::Object, "Objects",
     "The object's x position, in game units."},
    {"position_y", K::Reporter, "y position of %f", 0, 0, F::Object, "Objects",
     "The object's y position, in game units."},
    {"position_z", K::Reporter, "z position of %f", 0, 0, F::Object, "Objects",
     "The object's z position, in game units."},
};

const std::vector<std::string_view> kCategories = {"Events",      "Control",   "Objects",   "Sound and scenes",
                                                   "Paths",       "Variables", "Operators", "Input",
                                                   "Controllers", "Debug",     "Text",      "Screen"};

const std::vector<std::string_view> kButtons = {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1",         "R1",
                                                "L2",    "R2",     "START",  "SELECT",   "UP",         "DOWN",
                                                "LEFT",  "RIGHT",  "L3",     "R3",       "MOUSE_LEFT", "MOUSE_RIGHT"};

const std::vector<std::string_view> kDevices = {"pad", "analog", "mouse", "none"};
const std::vector<std::string_view> kSticks = {"left x", "left y", "right x", "right y"};

const Hat kHats[] = {
    {"on_create", "onCreate", "self", true},
    {"on_update", "onUpdate", "self, dt", true},
    {"on_touch_player", "onCollideWithPlayer", "self", true},
    {"on_interact", "onInteract", "self", true},
    {"on_interact_enter", "onInteractEnter", "self", true},
    {"on_interact_exit", "onInteractExit", "self", true},
    {"on_collision", "onCollision", "self", true},
    {"on_collision_end", "onCollisionEnd", "self", true},
    {"on_leave_walkable", "onLeaveWalkable", "self", true},
    {"on_button_press", "onButtonPress", "self, button", true},
    {"on_button_release", "onButtonRelease", "self, button", true},
    {"on_enable", "onEnable", "self", true},
    {"on_disable", "onDisable", "self", true},
    {"on_scene_start", "onSceneCreationEnd", "", false},
    {"on_trigger_enter", "onTriggerEnter", "index", false},
    {"on_trigger_exit", "onTriggerExit", "index", false},
    {"on_timeline_event", "onTimelineEvent", "eventId, eventNumber", false},
};

const std::set<std::string, std::less<>> kReserved = {
    // Lua 5.2 keywords
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local", "nil",
    "not", "or", "repeat", "return", "then", "true", "until", "while",
    // event parameters
    "self", "dt", "index", "button", "byPlayer", "eventId", "eventNumber",
    // psxsplash API tables
    "Actor", "Agent", "Animation", "Audio", "Camera", "Collision", "CollisionGroup", "Controls", "Convert", "Cutscene",
    "Debug", "Entity", "FixedPoint", "Input", "Interact", "Light", "MemCard", "Net", "Persist", "Player", "PSXMath",
    "Random", "Scene", "Screen", "SkinnedAnim", "Sprite", "Tile", "Timer", "Trigger", "UI", "Vec3",
    // tables the export generates
    "Strings", "TimelineEvents", "TriggerBoxes",
    // event functions: a local of that name would capture the function
    "onCreate", "onUpdate", "onCollideWithPlayer", "onInteract", "onInteractEnter", "onInteractExit", "onCollision",
    "onCollisionEnd", "onLeaveWalkable", "onButtonPress", "onButtonRelease", "onEnable", "onDisable",
    "onSceneCreationStart", "onSceneCreationEnd", "onTriggerEnter", "onTriggerExit", "onTimelineEvent",
    // helpers the generated Lua defines for wait blocks
    "tasks", "wait", "startTask", "resumeTask"};

}  // namespace blocks_detail

bool parseBlockColor(std::string_view s, int& r, int& g, int& b) {
    if (s.size() != 7 || s[0] != '#') return false;
    int v[6];
    for (int i = 0; i < 6; i++) {
        const char c = s[size_t(i + 1)];
        if (c >= '0' && c <= '9')
            v[i] = c - '0';
        else if (c >= 'a' && c <= 'f')
            v[i] = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            v[i] = c - 'A' + 10;
        else
            return false;
    }
    r = v[0] * 16 + v[1], g = v[2] * 16 + v[3], b = v[4] * 16 + v[5];
    return true;
}

std::string blockNameError(std::string_view name) {
    if (name.empty()) return "no name";
    bool ident = !(name[0] >= '0' && name[0] <= '9') && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
    if (!ident) return "not a name (letters, digits and _, not starting with a digit)";
    if (kReserved.count(name)) return "\"" + std::string(name) + "\" is reserved";
    return {};
}

const std::vector<BlockSpec>& blockCatalogue() { return kCatalogue; }

const BlockSpec* findBlockSpec(std::string_view op) {
    for (const BlockSpec& s : kCatalogue)
        if (s.op == op) return &s;
    return nullptr;
}

std::string_view hatCallback(std::string_view op) {
    for (const Hat& hat : kHats)
        if (hat.op == op) return hat.name;
    return {};
}

const std::vector<std::string_view>& blockButtons() { return kButtons; }

std::string blockButtonLabel(std::string_view button) {
    if (button == "MOUSE_LEFT") return "mouse left";
    if (button == "MOUSE_RIGHT") return "mouse right";
    return std::string(button);
}

const std::vector<std::string_view>& blockDevices() { return kDevices; }

const std::vector<std::string_view>& blockSticks() { return kSticks; }

bool blockTakesPlayer(const BlockSpec& spec) { return spec.label.find("%p") != std::string_view::npos; }

const std::vector<std::string_view>& blockCategories() { return kCategories; }

}  // namespace splash
