#include "engine_info.hh"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

namespace splash {

EngineInfo engineInfo(const std::vector<uint8_t>& exe) {
    EngineInfo info;
    auto find = [&](const char* s) {
        const size_t n = std::strlen(s);
        return std::search(exe.begin(), exe.end(), s, s + n);
    };
    auto has = [&](const char* s) { return find(s) != exe.end(); };
    info.pcdrvNames = has("scene_%d.splashpack");
    info.cdromDevice = has("CDRomDevice");
    info.archiveLoader = has("FileLoader: archive of");
    info.pcdrvNet = has("probe:net");
    static const char kNewer[] = "Scene is newer than this engine (splashpack v";
    if (auto at = find(kNewer); at != exe.end()) {
        const std::string rest(at + (sizeof(kNewer) - 1), std::min(exe.end(), at + (sizeof(kNewer) - 1) + 16));
        info.newestSplashpack = std::atoi(rest.c_str());
    }
    if (auto at = find("psxsplash disc read speed 2"); at != exe.end()) info.readSpeedTag = size_t(at - exe.begin());

    if (exe.size() < 2048 || std::memcmp(exe.data(), "PS-X EXE", 8) != 0) info.kind = EngineKind::NotExe;
    // The archive loader keys its files by the PCdrv names, so it goes first.
    else if (info.archiveLoader) info.kind = EngineKind::Archive;
    // Each loader names its files differently (psxsplash src/fileloader.cpp).
    else if (info.pcdrvNames) info.kind = EngineKind::Pcdrv;
    else info.kind = EngineKind::Cdrom;
    return info;
}

EngineInfo engineInfo(const std::filesystem::path& exe) {
    std::ifstream in(exe, std::ios::binary);
    if (!in) return {};
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return engineInfo(bytes);
}

}  // namespace splash
