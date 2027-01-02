#include "editor/live_export.hh"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <thread>

#include "editor/project.hh"

namespace editor {

LiveExport::~LiveExport() {
    if (m_job.valid()) m_job.wait();
}

void LiveExport::collect() {
    if (!m_job.valid() || m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    m_result = m_job.get();
    m_result->stats.engine = m_engine;
    m_result->stats.songs = m_songs;
    stampUnused(*m_result);
    if (m_result->ok()) m_lastGood = m_result;
    m_resultRev = m_jobRev;
}

void LiveExport::setEngine(const splash::EngineInfo& engine) {
    m_engine = engine;
    if (m_result) m_result->stats.engine = engine;
    if (m_lastGood) m_lastGood->stats.engine = engine;
}

void LiveExport::setSongs(const std::vector<splash::SongSize>& songs) {
    m_songs = songs;
    if (m_result) m_result->stats.songs = songs;
    if (m_lastGood) m_lastGood->stats.songs = songs;
}

void LiveExport::stampUnused(splash::ExportResult& r) const {
    r.stats.unusedFeatures = splash::kOptionalFeatures & ~(r.stats.features | m_otherFeatures);
}

void LiveExport::setOtherFeatures(uint32_t features) {
    m_otherFeatures = features;
    if (m_result) stampUnused(*m_result);
    if (m_lastGood) stampUnused(*m_lastGood);
}

void LiveExport::wait() {
    if (m_job.valid()) m_job.wait();
    collect();
}

void LiveExport::update(const Document& doc, double now) {
    collect();
    if (!m_seenRev || *m_seenRev != doc.revision() || m_seenGen != m_settingsGen) {
        m_seenRev = doc.revision();
        m_seenGen = m_settingsGen;
        m_seenAt = now;
        m_started = false;
    }
    if (m_started || m_job.valid() || now - m_seenAt < m_settle) return;
    m_started = true;
    m_jobRev = doc.revision();
    std::filesystem::path root = doc.projectRoot();
    m_job = std::async(std::launch::async, [scene = doc.scene(), root]() mutable {
        splash::ExportOptions opt;
        opt.dryRun = true;
        opt.vram = loadVramSettings(root);
        splash::ExportResult r;
        try {
            // Prefab instances filled in from their files as they are now.
            r.errors = splash::resolvePrefabs(scene, root);
            if (r.ok()) r = splash::exportSplashpack(scene, root, root / "scene.splashpack", opt);
        } catch (const std::exception& e) {
            r = {};
            r.errors.push_back(e.what());
        }
        // Tests stretch the export so a fast Release build cannot land it
        // before a check has seen the placeholder state.
        if (const char* ms = std::getenv("SPLASHEDIT_EXPORT_DELAY_MS"))
            std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(ms)));
        return r;
    });
}

}  // namespace editor
