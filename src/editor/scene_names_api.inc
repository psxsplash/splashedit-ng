// The tables of the scene's own names: not psxsplash's, the exporter writes
// them (core/triggernames.cpp, core/timelineevents.cpp). Their members are the
// open scene's, given to complete() as SceneTable. Hand-kept, unlike lua_api.inc.
{"TimelineEvents", "", ApiKind::Table, "TimelineEvents.<event name>", "The id of the scene's Timeline event of that name, to compare with onTimelineEvent's id."},
{"TriggerBoxes", "", ApiKind::Table, "TriggerBoxes.<object name>", "The index of the Trigger box on the object of that name, for Trigger.IsInside, Trigger.SetEnabled and onTriggerEnter's index. TriggerBoxes[\"Back yard\"] when the name is not one word."},
