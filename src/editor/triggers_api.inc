// The TriggerBoxes table: not psxsplash's, the exporter writes it
// (core/triggernames.cpp) for a scene whose scripts name it. Hand-kept, unlike
// lua_api.inc.
{"TriggerBoxes", "", ApiKind::Table, "TriggerBoxes.<object name>", "The index of the Trigger box on the object of that name, for Trigger.IsInside, Trigger.SetEnabled and onTriggerEnter's index. TriggerBoxes[\"Back yard\"] when the name is not one word."},
