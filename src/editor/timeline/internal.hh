#pragma once

// Helpers shared by the timeline model files. Not part of the public API.

#include <string>
#include <utility>
#include <vector>

#include "editor/document.hh"
#include "editor/timeline.hh"
#include "scene.hh"

namespace editor::timeline_detail {

class TimelineCommand : public Command {
  public:
    TimelineCommand(std::vector<splash::Cutscene> beforeC, std::vector<splash::Animation> beforeA,
                    std::vector<splash::Cutscene> afterC, std::vector<splash::Animation> afterA, std::string key)
        : m_beforeC(std::move(beforeC)),
          m_afterC(std::move(afterC)),
          m_beforeA(std::move(beforeA)),
          m_afterA(std::move(afterA)),
          m_key(std::move(key)) {}
    void apply(Document& doc) override {
        doc.cutscenesMut() = m_afterC;
        doc.animationsMut() = m_afterA;
    }
    void revert(Document& doc) override {
        doc.cutscenesMut() = m_beforeC;
        doc.animationsMut() = m_beforeA;
    }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const TimelineCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key) return false;
        m_afterC = n->m_afterC;
        m_afterA = n->m_afterA;
        return true;
    }

  private:
    std::vector<splash::Cutscene> m_beforeC, m_afterC;
    std::vector<splash::Animation> m_beforeA, m_afterA;
    std::string m_key;
};

// The scene's named Lua events (Scene::timelineEvents), as one step.
class TimelineEventsCommand : public Command {
  public:
    TimelineEventsCommand(std::vector<splash::TimelineEvent> before, std::vector<splash::TimelineEvent> after)
        : m_before(std::move(before)), m_after(std::move(after)) {}
    void apply(Document& doc) override { doc.sceneMut().timelineEvents = m_after; }
    void revert(Document& doc) override { doc.sceneMut().timelineEvents = m_before; }

  private:
    std::vector<splash::TimelineEvent> m_before, m_after;
};

// setTrackAxes()'s edit: the flags, and `shift` added to every key (edit.cpp).
bool replaceTrackAxes(Document& doc, SeqRef ref, int track, uint8_t keepAxes, bool relative, const KeyValue& shift);

}  // namespace editor::timeline_detail
