// Sound banks: the .SPB file psxsplash reads (its src/audio/soundbank.hh).
//   'S' 'B' version(1) 0 clipCount(u16) 0(u16)
//   clipCount x { nameLen(u8) name }, align 4
//   clipCount x { sizeBytes(u32) sampleRate(u16) loop(u8) flags(u8) ADPCM, align 4 }
// flags bit 0 is the reverb send, as in the scene .spu.

#include <stdexcept>

#include "../audio.hh"
#include "../budget.hh"
#include "../splashpack.hh"
#include "disc_internal.h"

namespace fs = std::filesystem;

namespace splash {

namespace {

bool bankChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}

void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}

void align4(std::vector<uint8_t>& b) {
    while (b.size() & 3) b.push_back(0);
}

}  // namespace

bool validBankName(const std::string& name) {
    if (name.empty() || name.size() > kBankNameMax) return false;
    for (char c : name)
        if (!bankChar(c)) return false;
    return true;
}

std::string bankFileName(const std::string& bank) {
    std::string n;
    for (char c : bank) n += (c >= 'a' && c <= 'z') ? char(c - 'a' + 'A') : c;
    return n + ".SPB";
}

const SoundBank* findBank(const std::vector<SoundBank>& banks, const std::string& name) {
    for (const SoundBank& b : banks)
        if (bankFileName(b.name) == bankFileName(name)) return &b;
    return nullptr;
}

std::vector<uint8_t> buildBankFile(const SoundBank& bank, const fs::path& projectRoot, std::string& error) {
    const std::string tag = "Sound bank " + bank.name + ": ";
    if (!validBankName(bank.name)) {
        error = tag + "a bank name is 1-15 letters, digits, _ or -";
        return {};
    }
    if (bank.clips.empty()) {
        error = tag + "it has no clips";
        return {};
    }
    if (bank.clips.size() > 0xFFFF) {
        error = tag + "too many clips";
        return {};
    }
    std::vector<uint8_t> out = {'S', 'B', 1, 0};
    put16(out, uint32_t(bank.clips.size()));
    put16(out, 0);
    for (size_t i = 0; i < bank.clips.size(); i++) {
        const BankClip& c = bank.clips[i];
        if (!validBankName(c.name)) {
            error = tag + "clip " + std::to_string(i + 1) + " needs a name of 1-15 letters, digits, _ or -";
            return {};
        }
        for (size_t k = 0; k < i; k++)
            if (bank.clips[k].name == c.name) {
                error = tag + "two clips are named " + c.name;
                return {};
            }
        out.push_back(uint8_t(c.name.size()));
        out.insert(out.end(), c.name.begin(), c.name.end());
    }
    align4(out);
    for (const BankClip& c : bank.clips) {
        if (c.clip.empty()) {
            error = tag + "clip " + c.name + " has no audio file";
            return {};
        }
        std::vector<uint8_t> data;
        try {
            MonoAudio src = loadAudioMono(projectRoot / c.clip);
            if (c.trimLeadingSilence) trimLeadingSilence(src);
            data = encodeSpuAdpcm(toPcm16(resample(src, c.sampleRate).samples), c.loop);
        } catch (const std::exception& e) {
            error = tag + e.what();
            return {};
        }
        put32(out, uint32_t(data.size()));
        put16(out, uint32_t(c.sampleRate));
        out.push_back(c.loop ? 1 : 0);
        out.push_back(c.reverbSend ? kClipReverbSend : 0);
        out.insert(out.end(), data.begin(), data.end());
        align4(out);
    }
    return out;
}

std::map<std::string, std::vector<uint8_t>> buildBankFiles(const std::vector<SoundBank>& banks,
                                                           const fs::path& projectRoot,
                                                           std::vector<std::string>& errors) {
    std::map<std::string, std::vector<uint8_t>> files;
    for (const SoundBank& b : banks) {
        const std::string file = bankFileName(b.name);
        if (files.count(file)) {
            errors.push_back("Two sound banks are named " + b.name + " (bank names ignore case)");
            continue;
        }
        std::string error;
        std::vector<uint8_t> data = buildBankFile(b, projectRoot, error);
        if (!error.empty()) {
            errors.push_back(error);
            continue;
        }
        files[file] = std::move(data);
    }
    return files;
}

void checkPreloads(const std::vector<std::string>& preload, const std::map<std::string, std::vector<uint8_t>>& files,
                   size_t spuUsed, std::vector<std::string>& warnings) {
    size_t used = spuUsed;
    for (const std::string& name : preload) {
        auto it = files.find(bankFileName(name));
        if (it == files.end()) {
            warnings.push_back("The scene preloads sound bank " + name +
                               ", which the project does not have (add it under Project Settings > Sound banks)");
            continue;
        }
        used += bankSpuBytes(it->second);
        if (used > kSpuRamCapacity)
            warnings.push_back("Sound bank " + name +
                               " does not fit in sound RAM after the scene's clips, reverb and the "
                               "banks before it (" +
                               std::to_string(used / 1024) + " of " + std::to_string(kSpuRamCapacity / 1024) +
                               " KB); psxsplash will not load it");
    }
}

std::optional<size_t> bankClipSpuBytes(const BankClip& c, const fs::path& projectRoot) {
    try {
        const AudioFileInfo ai = audioFileInfo(projectRoot / c.clip);
        return (spuAdpcmBytes(resampledCount(size_t(ai.frames), ai.rate, c.sampleRate), c.loop) + 15) & ~size_t(15);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

size_t bankSpuBytes(const std::vector<uint8_t>& f) {
    if (f.size() < 8 || f[0] != 'S' || f[1] != 'B') return 0;
    const size_t count = size_t(f[4] | (f[5] << 8));
    size_t o = 8;
    for (size_t i = 0; i < count && o < f.size(); i++) o += 1 + f[o];
    o = (o + 3) & ~size_t(3);
    size_t total = 0;
    for (size_t i = 0; i < count && o + 8 <= f.size(); i++) {
        const size_t sz = size_t(f[o]) | size_t(f[o + 1]) << 8 | size_t(f[o + 2]) << 16 | size_t(f[o + 3]) << 24;
        total += (sz + 15) & ~size_t(15);
        o = (o + 8 + sz + 3) & ~size_t(3);
    }
    return total;
}

}  // namespace splash
