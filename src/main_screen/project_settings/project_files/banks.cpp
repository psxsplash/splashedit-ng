#include "main_screen/project_settings/project_files/project_files.h"

namespace mainscreen {

std::mutex g_bankMutex;
std::optional<std::pair<int, std::string>> g_bankPicked;

static void SDLCALL onBankPicked(void* bank, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_bankMutex);
    g_bankPicked = std::make_pair(int(reinterpret_cast<intptr_t>(bank)), std::string(files[0]));
}

// A typed bank or clip name character: letters, digits, _ and - (psxsplash's
// soundbank.hh); anything else is dropped.
static int bankNameChar(ImGuiInputTextCallbackData* d) {
    const ImWchar c = d->EventChar;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    return ok ? 0 : 1;
}

// `stem` as a clip name: its letters, digits, _ and -, at most 15.
static std::string clipNameFrom(const std::string& stem) {
    std::string n;
    for (char c : stem) {
        if (n.size() == splash::kBankNameMax) break;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
            n += c;
        else if (c == ' ' || c == '.')
            n += '_';
    }
    return n.empty() ? std::string("clip") : n;
}

static std::string uniqueName(const std::string& base, const std::vector<std::string>& taken) {
    auto used = [&](const std::string& n) {
        for (const std::string& t : taken)
            if (splash::bankFileName(t) == splash::bankFileName(n)) return true;
        return false;
    };
    if (!used(base)) return base;
    for (int i = 2;; i++) {
        std::string n = base.substr(0, splash::kBankNameMax - std::to_string(i).size()) + std::to_string(i);
        if (!used(n)) return n;
    }
}

static const int kRates[] = {11025, 22050, 32000, 44100};

void soundBanksSection(ProjectSettings& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& caption = cx.caption;
    namespace fs = std::filesystem;
    const fs::path root = doc.projectRoot();
    static fs::path cachedRoot;
    static std::vector<splash::SoundBank> banks;
    static double readAt = -1;
    const double now = ImGui::GetTime();
    if (root != cachedRoot || now - readAt > 1.0) {
        cachedRoot = root;
        readAt = now;
        banks = editor::loadDiscSettings(root).banks;
    }
    // The rest of disc.json is the Disc section's: read it fresh, change only the banks.
    auto save = [&](std::vector<splash::SoundBank> next) {
        splash::DiscSettings ds = editor::loadDiscSettings(root);
        ds.banks = next;
        if (editor::saveDiscSettings(root, ds))
            banks = std::move(next);
        else
            notify(st, "Cannot write " + utf8(root / "disc.json"), true);
        readAt = now;
    };
    auto addClip = [&](int b, const std::string& rel) {
        if (b < 0 || b >= int(banks.size())) return;
        std::vector<splash::SoundBank> next = banks;
        std::vector<std::string> names;
        for (const splash::BankClip& c : next[size_t(b)].clips) names.push_back(c.name);
        const fs::path p(std::u8string(rel.begin(), rel.end()));
        splash::BankClip c;
        c.clip = rel;
        c.name = uniqueName(clipNameFrom(utf8(p.stem())), names);
        next[size_t(b)].clips.push_back(c);
        save(std::move(next));
    };
    {
        std::optional<std::pair<int, std::string>> picked;
        {
            std::lock_guard<std::mutex> lock(g_bankMutex);
            picked.swap(g_bankPicked);
        }
        if (picked && !root.empty()) {
            // As disc.json keeps files: relative inside the project, absolute outside it.
            std::error_code ec;
            const fs::path abs =
                fs::weakly_canonical(fs::path(std::u8string(picked->second.begin(), picked->second.end())), ec);
            const fs::path rel = abs.lexically_relative(fs::weakly_canonical(root, ec));
            const std::u8string u =
                (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
            addClip(picked->first, std::string(u.begin(), u.end()));
        }
    }

    const float stop = y;
    const bool sOpen = section("s_banks", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::music, color::textDim,
                               "Sound banks", true, true, false);
    if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;

    // A clip's sound RAM, from its file's header, as the audio inspector estimates it.
    // Each looked at now and then, not read every frame (#369).
    static std::map<std::string, std::pair<double, std::optional<size_t>>> sizes;
    auto clipBytes = [&](const splash::BankClip& c) {
        const std::string key = utf8(root) + "|" + c.clip + "|" + std::to_string(c.sampleRate) + (c.loop ? "L" : "");
        auto it = sizes.find(key);
        if (it == sizes.end() || now - it->second.first > 1.0)
            it = sizes.insert_or_assign(key, std::make_pair(now, splash::bankClipSpuBytes(c, root))).first;
        return it->second.second;
    };

    const std::vector<std::string>& audioFiles = projectFileLists(root, now).audio;
    int removeBank = -1;
    std::string report;
    // Drawn from a copy: a save in the loop replaces `banks` under it.
    const std::vector<splash::SoundBank> shown = banks;
    for (size_t b = 0; b < shown.size(); ++b) {
        const splash::SoundBank& bank = shown[b];
        ImGui::PushID(int(3000 + b));
        const std::string bid = "banks.bank" + std::to_string(b);
        // Header: the name, its size, remove.
        const ImRect hr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
        const ImRect nr(ImVec2(hr.Min.x, hr.Min.y + 2), ImVec2(hr.Min.x + 140, hr.Max.y - 2));
        nameRect(bid + ".name", nr);
        std::string typed;
        if (textField("bankname", nr, bank.name, &typed, "bank name", splash::kBankNameMax, bankNameChar)) {
            std::vector<std::string> others;
            for (size_t k = 0; k < banks.size(); ++k)
                if (k != b) others.push_back(banks[k].name);
            std::vector<splash::SoundBank> next = banks;
            next[b].name = typed.empty() ? bank.name : uniqueName(typed, others);
            save(std::move(next));
        }
        size_t bytes = 0;
        bool unknown = false;
        for (const splash::BankClip& c : bank.clips) {
            if (std::optional<size_t> n = clipBytes(c))
                bytes += *n;
            else
                unknown = true;
        }
        std::string info =
            std::to_string(bank.clips.size()) + (bank.clips.size() == 1 ? " clip, " : " clips, ") + fmtKB(int(bytes));
        const bool bad = bank.clips.empty() || unknown;
        if (bank.clips.empty())
            info = "no clips yet";
        else if (unknown)
            info += ", file missing";
        const float ty = centerY(f.regular, type::body, hr.Min.y, hr.Max.y);
        text(dl, ImVec2(nr.Max.x + space::sm, ty), f.regular, type::body, bad ? color::warn : color::textDim,
             info.c_str());
        const float bw = 22;
        const ImRect del(ImVec2(hr.Max.x - bw, hr.Min.y + 3), ImVec2(hr.Max.x, hr.Max.y - 3));
        nameRect(bid + ".remove", del);
        if (iconButton("bremove", del, icon::x, false, "Remove bank (its audio files stay in the project)"))
            removeBank = int(b);
        y += 28;
        report += "\nsound banks: " + bank.name + " " + std::to_string(bank.clips.size()) + " clips";

        // Clips: the name Lua plays it by, the file, the rate, loop, remove.
        int removeClip = -1;
        for (size_t i = 0; i < bank.clips.size(); ++i) {
            const splash::BankClip& c = bank.clips[i];
            ImGui::PushID(int(i));
            const std::string cid = bid + ".clip" + std::to_string(i);
            const ImRect rr(ImVec2(x0 + space::sm + 16, y), ImVec2(x1 - space::sm, y + 28));
            const float rx = rr.Max.x - bw;
            const ImRect cdel(ImVec2(rx, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            const ImRect sw(ImVec2(rx - space::sm - 30, rr.GetCenter().y - 8),
                            ImVec2(rx - space::sm, rr.GetCenter().y + 8));
            const ImRect rate(ImVec2(sw.Min.x - space::sm - 92, rr.Min.y + 2),
                              ImVec2(sw.Min.x - space::sm, rr.Max.y - 2));
            const ImRect cn(ImVec2(rr.Min.x, rr.Min.y + 2), ImVec2(rate.Min.x - space::sm, rr.Max.y - 2));
            nameRect(cid + ".name", cn);
            std::string typedClip;
            if (textField("clipname", cn, c.name, &typedClip, "clip name", splash::kBankNameMax, bankNameChar) &&
                !typedClip.empty()) {
                std::vector<std::string> others;
                for (size_t k = 0; k < bank.clips.size(); ++k)
                    if (k != i) others.push_back(bank.clips[k].name);
                bool clash = false;
                for (const std::string& o : others) clash = clash || o == typedClip;
                if (clash) {
                    notify(st, "Bank " + bank.name + " already has a clip named " + typedClip, true);
                } else {
                    std::vector<splash::SoundBank> next = banks;
                    next[b].clips[i].name = typedClip;
                    save(std::move(next));
                }
            }
            const fs::path fp(std::u8string(c.clip.begin(), c.clip.end()));
            const std::optional<size_t> cb = clipBytes(c);
            const std::string file = utf8(fp.filename()) + (cb ? "  " + fmtKB(int(*cb)) : std::string("  missing"));
            // Its file under it, in the caption size.
            dl->PushClipRect(ImVec2(rr.Min.x, rr.Max.y), ImVec2(rr.Max.x, rr.Max.y + 18), true);
            text(dl, ImVec2(rr.Min.x + space::xs, rr.Max.y + 1), f.regular, type::caption,
                 cb ? color::textFaint : color::warn, file.c_str());
            dl->PopClipRect();
            nameRect(cid + ".rate", rate);
            std::vector<const char*> rates = {"11025 Hz", "22050 Hz", "32000 Hz", "44100 Hz"};
            int cur = -1;
            for (int k = 0; k < 4; k++)
                if (kRates[k] == c.sampleRate) cur = k;
            const std::string shown = std::to_string(c.sampleRate) + " Hz";
            const int pick = dropdownMenu("cliprate", rate, nullptr, shown.c_str(), rates, cur);
            if (pick >= 0 && kRates[pick] != c.sampleRate) {
                std::vector<splash::SoundBank> next = banks;
                next[b].clips[i].sampleRate = kRates[pick];
                save(std::move(next));
            }
            if (ImGui::IsMouseHoveringRect(rate.Min, rate.Max))
                tooltip(
                    "The clip is resampled to this at export. Lower takes less sound RAM and sounds duller; 22050 is a "
                    "good middle.");
            nameRect(cid + ".loop", sw);
            if (toggle("cliploop", sw, c.loop)) {
                std::vector<splash::SoundBank> next = banks;
                next[b].clips[i].loop = !c.loop;
                save(std::move(next));
            }
            if (ImGui::IsMouseHoveringRect(sw.Min, sw.Max))
                tooltip(c.loop ? "Loops: plays again from the start when it ends, until stopped."
                               : "Plays once. Switch on to loop.");
            nameRect(cid + ".remove", cdel);
            if (iconButton("cremove", cdel, icon::x, false, "Remove clip")) removeClip = int(i);
            report += "\nsound banks: " + bank.name + "/" + c.name + " " + c.clip + " " + std::to_string(c.sampleRate) +
                      (c.loop ? " loop" : " once");
            ImGui::PopID();
            y += 28 + 18;
        }
        if (removeClip >= 0) {
            std::vector<splash::SoundBank> next = banks;
            next[b].clips.erase(next[b].clips.begin() + removeClip);
            save(std::move(next));
        }
        // Add a clip: the project's audio files, then "Choose file...".
        std::vector<const char*> add;
        for (const std::string& a : audioFiles) add.push_back(a.c_str());
        add.push_back("Choose file...");
        const ImRect addRow(ImVec2(x0 + space::sm + 16, y + space::xs),
                            ImVec2(x0 + space::sm + 16 + 180, y + space::xs + size::field));
        nameRect(bid + ".addclip", addRow);
        const int clipPick = dropdownMenu((bid + ".addclip").c_str(), addRow, icon::plus, "Add clip", add, -1);
        if (clipPick >= 0 && clipPick < int(audioFiles.size())) {
            addClip(int(b), audioFiles[size_t(clipPick)]);
        } else if (clipPick == int(audioFiles.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("bankclip", onBankPicked, reinterpret_cast<void*>(intptr_t(b)), kAudioFilter, 1,
                                   root.empty() ? nullptr : loc.c_str(), false);
        }
        y += size::field + space::xs + space::sm;
        ImGui::PopID();
    }
    if (removeBank >= 0) {
        std::vector<splash::SoundBank> next = banks;
        next.erase(next.begin() + removeBank);
        save(std::move(next));
    }
    float addW = 0;
    if (button("banks.add", ImVec2(x0 + space::sm, y), icon::plus, "Add bank", ButtonKind::Secondary, &addW,
               "A new, empty bank. Name it, then add its clips.") &&
        !root.empty()) {
        std::vector<std::string> names;
        for (const splash::SoundBank& sb : banks) names.push_back(sb.name);
        std::vector<splash::SoundBank> next = banks;
        next.push_back({uniqueName("bank", names), {}});
        save(std::move(next));
    }
    nameRect("banks.add", ImRect(ImVec2(x0 + space::sm, y), ImVec2(x0 + space::sm + addW, y + size::field)));
    y += size::field + space::sm;
    caption(
        "A scene loads banks with it (its Sound banks section); Lua: Audio.LoadBank(\"forest\"), "
        "Audio.Play(\"forest/bird\"), Audio.UnloadBank(\"forest\").",
        color::textFaint);
    if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty())
        scriptLine("soundbanks", "sound banks: " + std::to_string(banks.size()) + " banks" + report);
    endSectionCard(dl, sOpen, x0, x1, stop, y);
}

}  // namespace mainscreen
