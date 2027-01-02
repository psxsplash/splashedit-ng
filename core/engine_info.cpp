#include "engine_info.hh"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "support/binstruct.h"
#include "support/typestring-wrapper.h"

namespace splash {

typedef PCSX::BinStruct::Field<PCSX::BinStruct::CString<4>, TYPESTRING("Signature")> Signature;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt16, TYPESTRING("Version")> Version;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt16, TYPESTRING("BlockLength")> BlockLength;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("HeapStart")> HeapStart;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("HeapEnd")> HeapEnd;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("StackReserve")> StackReserve;
typedef PCSX::BinStruct::RepeatedField<PCSX::BinStruct::UInt8, TYPESTRING("Reserved"), 12> Reserved;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::CString<8>, TYPESTRING("Id")> Id;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt16, TYPESTRING("TagVersion")> TagVersion;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt8, TYPESTRING("LoaderKind")> LoaderKind;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt8, TYPESTRING("Reserved2")> Reserved2;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("FeatureBits")> FeatureBits;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt16, TYPESTRING("OldestSplashpackVersion")> OldestSplashpackVersion;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt16, TYPESTRING("NewestSplashpackVersion")> NewestSplashpackVersion;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("OT_SIZE")> OT_SIZE;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("BUMP_SIZE")> BUMP_SIZE;
typedef PCSX::BinStruct::Field<PCSX::BinStruct::UInt32, TYPESTRING("GivenBack")> GivenBack;
typedef PCSX::BinStruct::RepeatedField<PCSX::BinStruct::UInt32, TYPESTRING("Optional"), 16> Optional;

typedef PCSX::BinStruct::Struct<TYPESTRING("InfoBlock"), Signature, Version, BlockLength, HeapStart, HeapEnd,
                                StackReserve, Reserved, Id, TagVersion, LoaderKind, Reserved2, FeatureBits,
                                OldestSplashpackVersion, NewestSplashpackVersion, OT_SIZE, BUMP_SIZE, GivenBack,
                                Optional>
    InfoBlock;

EngineInfo engineInfoLegacy(const std::vector<uint8_t>& exe) {
    EngineInfo info;
    auto find = [&](const char* s) {
        const size_t n = std::strlen(s);
        return std::search(exe.begin(), exe.end(), s, s + n);
    };
    auto has = [&](const char* s) { return find(s) != exe.end(); };
    info.pcdrvNet = has("probe:net");
    info.luaDecimals = false;
    static const char kNewer[] = "Scene is newer than this engine (splashpack v";
    if (auto at = find(kNewer); at != exe.end()) {
        const std::string rest(at + (sizeof(kNewer) - 1), std::min(exe.end(), at + (sizeof(kNewer) - 1) + 16));
        info.newestSplashpack = std::atoi(rest.c_str());
    }
    if (auto at = find("psxsplash disc read speed 2"); at != exe.end()) info.readSpeedTag = size_t(at - exe.begin());

    if (exe.size() < 2048 || std::memcmp(exe.data(), "PS-X EXE", 8) != 0) info.kind = EngineKind::NotExe;
    // The archive loader keys its files by the PCdrv names, so it goes first.
    else if (has("FileLoader: archive of"))
        info.kind = EngineKind::Archive;
    // Each loader names its files differently (psxsplash src/storage/fileloader.cpp).
    else if (has("scene_%d.splashpack"))
        info.kind = EngineKind::Pcdrv;
    else
        info.kind = EngineKind::Cdrom;
    return info;
}

EngineInfo engineInfo(const std::vector<uint8_t>& exe) {
    if (exe.size() < 2048 || std::string_view{reinterpret_cast<const char*>(exe.data()), 8} != "PS-X EXE")
        return engineInfoLegacy(exe);
    PCSX::IO<PCSX::File> infoBlockBuffer =
        new PCSX::BufferFile(const_cast<uint8_t*>(exe.data()) + 0x780, 0x80, PCSX::BufferFile::BORROW);
    InfoBlock infoBlock;

    infoBlock.deserialize(infoBlockBuffer);
    if (std::string_view{infoBlock.get<Signature>().value} != "NGTB") return engineInfoLegacy(exe);
    if (infoBlock.get<Version>().value != 1) return engineInfoLegacy(exe);
    if (std::string_view{infoBlock.get<Id>().value} != "PSXSPLSH") return engineInfoLegacy(exe);
    if (infoBlock.get<TagVersion>().value != 1) return engineInfoLegacy(exe);

    // The block has no field for the read speed tag, so that still comes from the strings.
    EngineInfo info = engineInfoLegacy(exe);
    info.pcdrvNet = (infoBlock.get<FeatureBits>().value & 0x00000002) != 0;
    info.luaDecimals = (infoBlock.get<FeatureBits>().value & 0x02000000) != 0;
    switch (infoBlock.get<LoaderKind>().value) {
        case 0:
            info.kind = EngineKind::Pcdrv;
            break;
        case 1:
            info.kind = EngineKind::Cdrom;
            break;
        case 2:
            info.kind = EngineKind::Archive;
            break;
    }

    info.heapStart = infoBlock.get<HeapStart>().value;
    info.heapTop = infoBlock.get<HeapEnd>().value;  // the stack reserve is already out
    info.newestSplashpack = infoBlock.get<NewestSplashpackVersion>().value;
    info.givenBack = infoBlock.get<GivenBack>().value;  // 0 in an older engine's
    // Bit number << 24 | bytes; an older engine has zeros there too.
    for (const auto& o : infoBlock.get<Optional>().value)
        if (const uint32_t v = o.value; v) info.optional.push_back({1u << (v >> 24 & 31), v & 0xffffff});

    return info;
}

EngineInfo engineInfo(const std::filesystem::path& exe) {
    std::ifstream in(exe, std::ios::binary);
    if (!in) return {};
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return engineInfo(bytes);
}

std::string featureNames(uint32_t features) {
    static constexpr std::pair<uint32_t, const char*> kNames[] = {{kFeatureAgents, "agents"},
                                                                  {kFeatureCutscene, "cutscenes and animations"},
                                                                  {kFeatureMemCard, "the memory card"},
                                                                  {kFeatureMovie, "movies"},
                                                                  {kFeatureMusic, "songs"},
                                                                  {kFeatureNet, "networking"},
                                                                  {kFeatureParticles, "particles"},
                                                                  {kFeatureShadows, "shadows"},
                                                                  {kFeatureSkin, "skinned meshes"},
                                                                  {kFeatureSprites, "sprites and tilemaps"},
                                                                  {kFeatureTerrain, "terrain"}};
    std::string out;
    for (const auto& [bit, name] : kNames)
        if (features & bit) out += (out.empty() ? "" : ", ") + std::string(name);
    return out;
}

std::string luaDecimalsNote(const EngineInfo& info, const std::string& exe, const std::string& script) {
    if (info.luaDecimals || script.empty()) return {};
    return exe + " can't load " + script +
           ": the script has a number with a point in it, such as 0.5, and this psxsplash is from before those. "
           "Update psxsplash.";
}

}  // namespace splash
