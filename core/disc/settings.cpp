#include "disc_internal.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace splash {

using namespace disc_detail;

DiscSettings readDiscSettings(const fs::path& file) {
    DiscSettings s;
    if (file.empty()) return s;
    std::ifstream in(file, std::ios::binary);
    if (!in) return s;
    nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return s;
    auto str = [&](const char* key, std::string& v) {
        auto it = j.find(key);
        if (it != j.end() && it->is_string()) v = it->get<std::string>();
    };
    str("volume", s.volume);
    str("licence", s.licence);
    auto tr = j.find("tracks");
    if (tr != j.end() && tr->is_array())
        for (const auto& t : *tr)
            if (t.is_string()) s.tracks.push_back(t.get<std::string>());
    auto mv = j.find("movies");
    if (mv != j.end() && mv->is_array())
        for (const auto& m : *mv)
            if (m.is_string()) s.movies.push_back(m.get<std::string>());
    auto bk = j.find("banks");
    if (bk != j.end() && bk->is_array())
        for (const auto& b : *bk) {
            if (!b.is_object()) continue;
            SoundBank bank;
            bank.name = b.value("name", "");
            auto cl = b.find("clips");
            if (cl != b.end() && cl->is_array())
                for (const auto& c : *cl) {
                    if (!c.is_object()) continue;
                    BankClip clip;
                    clip.clip = c.value("clip", "");
                    clip.name = c.value("name", "");
                    clip.sampleRate = c.value("sampleRate", 22050);
                    clip.loop = c.value("loop", false);
                    clip.reverbSend = c.value("reverbSend", true);
                    clip.trimLeadingSilence = c.value("trimLeadingSilence", false);
                    bank.clips.push_back(std::move(clip));
                }
            s.banks.push_back(std::move(bank));
        }
    auto logo = j.find("bootLogo");
    if (logo != j.end() && logo->is_boolean()) s.bootLogo = logo->get<bool>();
    auto speed = j.find("singleSpeed");
    if (speed != j.end() && speed->is_boolean()) s.singleSpeed = speed->get<bool>();
    return s;
}

bool writeDiscSettings(const fs::path& file, const DiscSettings& s) {
    if (file.empty()) return false;
    nlohmann::json j = nlohmann::json::object();
    j["volume"] = s.volume;
    j["licence"] = s.licence;
    if (!s.tracks.empty()) j["tracks"] = s.tracks;  // written only when there is music
    if (!s.movies.empty()) j["movies"] = s.movies;  // and when there are movies
    if (!s.banks.empty()) {  // and banks
        nlohmann::json banks = nlohmann::json::array();
        for (const SoundBank& b : s.banks) {
            nlohmann::json clips = nlohmann::json::array();
            for (const BankClip& c : b.clips) {
                nlohmann::json cj = {{"clip", c.clip}, {"name", c.name}, {"sampleRate", c.sampleRate}};
                if (c.loop) cj["loop"] = true;
                if (!c.reverbSend) cj["reverbSend"] = false;
                if (c.trimLeadingSilence) cj["trimLeadingSilence"] = true;
                clips.push_back(std::move(cj));
            }
            banks.push_back({{"name", b.name}, {"clips", std::move(clips)}});
        }
        j["banks"] = std::move(banks);
    }
    if (!s.bootLogo) j["bootLogo"] = false;  // written only when it is off
    if (s.singleSpeed) j["singleSpeed"] = true;  // and this only when it is on
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << j.dump(2) << '\n';
    out.close();
    return !out.fail();
}

std::string volumeName(const std::string& from) {
    std::string v;
    for (char ch : from) {
        char u = (ch >= 'a' && ch <= 'z') ? char(ch - 32) : ch;
        if (nameChar(u) && v.size() < 31) v += u;
    }
    return v;
}

std::string discVolume(const std::string& volume, const std::string& title) {
    std::string v = volumeName(volume);
    if (v.empty()) v = volumeName(title);
    return v.empty() ? "PSXSPLASH" : v;
}

}  // namespace splash
