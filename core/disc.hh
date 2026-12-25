// Disc images: an ISO 9660 filesystem in raw Mode 2 Form 1 sectors (.bin)
// plus its .cue, the form a PS1 boots from and a burner writes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "engine_info.hh"
#include "splashpack.hh"

namespace splash {

constexpr size_t kRawSectorSize = 2352;

// XA subheader submode bits.
constexpr uint8_t kSubmodeEor = 0x01, kSubmodeData = 0x08, kSubmodeEof = 0x80;

// One raw sector at `lba`: sync, BCD header (lba + 150), subheader written
// twice, 2048 bytes of `data`, EDC, then P and Q parity over the sector with
// its address zeroed.
void encodeForm1(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode);
// The same as Form 2: subheader with `submode` twice, 2324 bytes of `data`
// (zeros when null), EDC over the subheader and data at raw 2348, no ECC.
void encodeForm2(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode);

// One sector of a disc licence (the system area, LBA 0-15): its 8-byte XA
// subheader as the file holds it, and its data. Form 2 (sub[2] & 0x20) uses
// all 2324 bytes, Form 1 the first 2048.
struct LicenceSector {
    uint8_t sub[8];
    uint8_t data[2324];
};

// Splits a licence file into 12 or 16 sectors. Accepted sizes: 12 or 16
// sectors of 2336 bytes (mkpsxiso/PsyQ: subheader, then the data; the rest is
// EDC/ECC, recomputed), of 2352 bytes (raw .bin sectors: the 16-byte sync and
// header are skipped, then as 2336), or of 2048 bytes (data only, as
// psximager's .sys: each gets the Form 1 data subheader 00 00 08 00 00 00 08
// 00). Any other size returns no sectors and sets `error`, naming the size.
std::vector<LicenceSector> parseLicence(const std::vector<uint8_t>& bytes, std::string& error);

// The "psxsplash" licence: psxsplash's own logo in the Japan layout (12 x 2336
// bytes), the "Created with psxsplash" text at LBA 4.
const std::vector<uint8_t>& psxsplashLicence();

// A licence logo model: a TMD file (id 0x41, flags 0, one object) whose
// primitives are all mode 0x20 (flat triangle, ilen 3), at most 14336 bytes
// (7 sectors). Bytes after the TMD's tables are allowed. `ok` false gives the
// failing check in `error`; `triangles` is the primitive count when ok.
struct TmdCheck {
    bool ok = false;
    std::string error;
    int triangles = 0;
};
TmdCheck checkLicenceTmd(const std::vector<uint8_t>& tmd);

// "" when `line` can be a licence text line (at most `maxLen` bytes of
// printable ASCII, 0x20-0x7E), else why not.
std::string licenceLineError(const std::string& line, size_t maxLen = 32);

// The region a licence's layout is for. Japan: filler in sectors 0-3 and
// around the text, the text ended by '\n'. America and Europe (retail discs
// of both lay out the same): zeros in sectors 0-3 and after the text, the
// bottom line up to 38 bytes and ended by 0x00.
enum class LicenceRegion { Japan, America, Europe };
const char* licenceRegionName(LicenceRegion region);  // "japan", "america", "europe"
bool parseLicenceRegion(const std::string& name, LicenceRegion& region);
// Japan when sector 0's data starts with '0' (the filler), else America:
// America and Europe licences cannot be told apart.
LicenceRegion licenceRegionOf(const std::vector<LicenceSector>& sectors);

// A 12 x 2336-byte licence (28032 bytes) as SPLASHLICENSE.DAT is laid out.
// Every sector: subheader 00 00 08 00 00 00 08 00, 2048 data bytes, 280 zero
// bytes. The data starts as filler, 32 lines of 63 '0' and '\n'. Sector 4:
// data[0..31] `top`, data[32..63] `bottom` (each space-padded to 32), and
// data[64] a '\n' after the 64 text bytes, as SPLASHLICENSE.DAT has it.
// Sectors 5-11: `tmd` in consecutive 2048-byte chunks; data past its end
// stays filler. That is the Japan layout; America and Europe instead have
// sectors 0-3 data all zero and sector 4 data[0..31] `top` (space-padded),
// then `bottom` from data[32] (up to 38 bytes, space-padded to 32 when
// shorter), then zeros to the end of the sector, no '\n'. Returns false
// with `error` set (from checkLicenceTmd or licenceLineError, "Top line: " /
// "Bottom line: " prefixed) and `out` untouched when a check fails.
bool buildLicence(const std::vector<uint8_t>& tmd, const std::string& top, const std::string& bottom,
                  std::vector<uint8_t>& out, std::string& error, LicenceRegion region = LicenceRegion::Japan);

// What buildLicence put in a licence: the data of sectors 5-11 (14336
// bytes, the TMD and whatever follows it), and sector 4's data[0..31] and
// the bottom line from data[32] to the first '\n' or 0x00 (at most 38
// bytes), each with trailing spaces trimmed. Both empty with fewer than 12 sectors.
std::vector<uint8_t> licenceTmd(const std::vector<LicenceSector>& sectors);
std::pair<std::string, std::string> licenceText(const std::vector<LicenceSector>& sectors);

// A project's disc settings file (disc.json, or `disc` in its project file,
// core/project_file.hh): {"volume": "...", "licence":
// "...", "tracks": ["...", ...]}. `volume` empty = the volume name comes from
// the title. `licence` "" (the default) or "psxsplash" = psxsplashLicence(),
// "none" = no licence data, else a licence file (relative paths against the
// project root). `tracks` are the
// CD-DA music tracks in disc order, audio files (isAudioFile), relative paths
// against the project root with '/' separators: the first is disc track 2
// (track 1 is the data), which psxsplash's Audio.PlayCDDA(2) plays. A missing
// or unreadable file, or a value that is not a string, reads as the defaults;
// a "tracks" entry that is not a string is skipped. "bootLogo": false = the
// disc boots the psxsplash build without the boot logo (the editor picks
// psxsplash-cdrom-nologo); missing or not a bool reads as true, and it is
// written only when false. `movies` are STR files (loadMovie) in the same form
// as tracks, written only when there are any: Movie.Play("INTRO") plays
// intro.str. `songs` are tracker modules (loadSong) in the same form, written
// only when there are any: Music.Play("NIGHT") plays night.xm. "singleSpeed": true = psxsplash reads the whole disc at single
// speed, for burned discs (a console's laser can read a CD-R perfectly at single
// and badly at double); written only when true. writeDiscSettings returns false
// when the file cannot be written.
// A sound bank: clips psxsplash loads and unloads together, from a scene's
// preload list (SceneSettings::preloadBanks) or Lua (Audio.LoadBank), into
// BANKS/<NAME>.SPB on the disc (bankFileName). Each clip is encoded as an
// AudioComponent's is.
struct BankClip {
    std::string clip;  // project-relative audio file
    std::string name;  // what Lua plays it by: "bank/name"
    int sampleRate = 22050;
    bool loop = false;
    bool reverbSend = true;
    bool trimLeadingSilence = false;
};
struct SoundBank {
    std::string name;
    std::vector<BankClip> clips;
};
// psxsplash's limits: names of 1-15 letters, digits, '_' or '-'; bank names
// ignore case, clip names do not.
constexpr size_t kBankNameMax = 15;
constexpr size_t kMaxBanksLoaded = 8;
bool validBankName(const std::string& name);
// "FOREST.SPB" for "forest".
std::string bankFileName(const std::string& bank);
// The .SPB psxsplash reads (its src/soundbank.hh): every clip encoded. Sets
// `error` and returns nothing when a clip cannot be read or a name is invalid.
std::vector<uint8_t> buildBankFile(const SoundBank& bank, const std::filesystem::path& projectRoot,
                                   std::string& error);
// Sound RAM a clip will take (16-byte blocks), from its file's header without
// encoding it; nothing when the file cannot be read.
std::optional<size_t> bankClipSpuBytes(const BankClip& clip, const std::filesystem::path& projectRoot);
// Sound RAM the bank takes (16-byte blocks), from the encoded file.
size_t bankSpuBytes(const std::vector<uint8_t>& file);
const SoundBank* findBank(const std::vector<SoundBank>& banks, const std::string& name);
// Every project bank encoded, keyed by bankFileName; errors for a bank that
// cannot be built. Shared by the disc and Play.
std::map<std::string, std::vector<uint8_t>> buildBankFiles(const std::vector<SoundBank>& banks,
                                                           const std::filesystem::path& projectRoot,
                                                           std::vector<std::string>& errors);
// Warnings for a scene's preload list: a bank the project does not have, and
// banks that do not fit in sound RAM after the scene's clips and reverb
// (`spuUsed` bytes): psxsplash refuses those when the scene loads.
void checkPreloads(const std::vector<std::string>& preload, const std::map<std::string, std::vector<uint8_t>>& files,
                   size_t spuUsed, std::vector<std::string>& warnings);

struct DiscSettings {
    std::string volume;
    std::string licence;
    std::vector<std::string> tracks;
    std::vector<std::string> movies;
    std::vector<SoundBank> banks;
    std::vector<std::string> songs;
    bool bootLogo = true;
    bool singleSpeed = false;
};
DiscSettings readDiscSettings(const std::filesystem::path& file);
bool writeDiscSettings(const std::filesystem::path& file, const DiscSettings& s);

// `from` as a volume name: letters upper-cased, everything but A-Z 0-9 _
// dropped, at most 31 characters (possibly empty).
std::string volumeName(const std::string& from);
// The volume name a disc gets: volumeName(volume), or volumeName(title) when
// that is empty, or PSXSPLASH when both are.
std::string discVolume(const std::string& volume, const std::string& title);

// The licence sectors `licence` names (as DiscSettings::licence): none for
// "none", else parseLicence of the file or the built-in bytes. Sets `error` (and
// returns none) when the file cannot be read or has a bad size.
std::vector<LicenceSector> resolveLicence(const std::string& licence, const std::filesystem::path& projectRoot,
                                          std::string& error);

// A file on the disc. `path` is "NAME.EXT" or "DIR/NAME.EXT", upper case, no
// ";1": the writer adds the version. With `mode2`, `data` is whole Mode 2
// sectors of kMode2Sector bytes, a subheader then its payload, as a movie has to
// be for its XA audio to reach the drive: each sector is written with the
// subheader it came with (its EDC and ECC computed here) and the directory gives
// the file's size as 2048 bytes a sector, as mkpsxiso does.
struct DiscFile {
    std::string path;
    std::vector<uint8_t> data;
    bool mode2 = false;
};

constexpr size_t kMode2Sector = 2336;

// `file` as MOVIES/<STEM>.STR, in any of three layouts: 2336-byte sectors, 2352-byte
// raw sectors (the sync and header dropped) or 2048-byte video-only sectors (given
// Form 1 subheaders). A .sbs (movie texture) goes as
// plain data, MOVIES/<STEM>.SBS, for Movie.PlayOn. The stem is upper-cased. Throws
// std::runtime_error when the file is none of these or has no video sector. A .srt goes as plain data too,
// MOVIES/<STEM>.SRT: the player shows it over the movie of the same name.
DiscFile loadMovie(const std::filesystem::path& file);

// What a movie file is, for a list, from its start alone: a long movie is not
// read to draw a row. `ok` when loadMovie would take it by the look of it;
// `sbs` when it is frames for Movie.PlayOn, whose size only the mesh it plays on
// says. `sectors` are its sectors on the disc, 150 a second at double speed. For a .srt (`srt`), read whole as the
// player reads it: the subtitles it shows, and by their number in the file the ones it leaves out (no time line
// "00:00:01,500 --> 00:00:04,000" and text) and the ones wider than the screen's two rows of 40 characters.
struct MovieInfo {
    bool ok = false;
    bool sbs = false;
    bool srt = false;
    uint32_t subtitles = 0;
    std::vector<uint32_t> leftOut, wide;
    bool audio = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t sectors = 0;
};
MovieInfo movieInfo(const std::filesystem::path& file);

// A .str, .sbs or .srt file, whatever its case.
bool isMovieFile(const std::filesystem::path& file);
// Whether the file's stem can be a name on the disc and in Movie.Play: A-Z, 0-9
// and _ once upper-cased, 8 characters at most.
bool movieNameFits(const std::filesystem::path& file);

// A FastTracker 2 module (.xm) or a ProTracker one (.mod) as the two files psxsplash's Music.Play
// loads: `patterns` is MUSIC/<STEM>.XMP, which stays in the console's RAM while the song plays, and
// `samples` MUSIC/<STEM>.SMP, which goes to sound RAM. One SPU voice per channel. Throws
// std::runtime_error with the converter's reason when the file is not a module it can convert.
struct Song {
    DiscFile patterns, samples;
    unsigned channels = 0;
};
Song loadSong(const std::filesystem::path& file);
// What each of the project's songs that converts takes on the console, for the meters (budget.hh).
std::vector<SongSize> songSizes(const std::filesystem::path& projectRoot, const std::vector<std::string>& songs);
bool isSongFile(const std::filesystem::path& file);

// The project's songs (DiscSettings::songs, relative to `projectRoot`) as the files of a disc or a
// PCdrv image. One that is missing, does not convert, or has the name of one before it is left out,
// with "song <file>: <why>" in `errors`.
std::vector<DiscFile> songFiles(const std::filesystem::path& projectRoot, const std::vector<std::string>& songs,
                                std::vector<std::string>& errors);

// A CD-DA track as written: `start` is its INDEX 01 LBA (after its 150-sector
// pregap), `sectors` its PCM sectors (the pregap not counted).
struct DiscTrack {
    uint32_t start = 0;
    uint32_t sectors = 0;
};

// An archive entry as writeArchiveImage laid it out. `size` is the file's
// bytes (what the engine gets back), `sectors` what it takes on the disc;
// `lz4Sequences` counts the sequences (token, literals, match) of an LZ4
// entry, each a turn of the engine's decompression loop.
struct ArchiveEntryInfo {
    std::string name;
    uint32_t lba = 0;
    uint32_t sectors = 0;
    uint32_t size = 0;
    bool lz4 = false;
    bool stream = false;
    uint32_t lz4Sequences = 0;
};

struct DiscInfo {
    uint32_t sectors = 0;      // every sector in the .bin: data, trailing gap, pregaps and audio
    uint32_t dataSectors = 0;  // the data track (track 1), trailing gap included
    std::vector<DiscTrack> tracks;  // disc tracks 2, 3, ...
    std::vector<ArchiveEntryInfo> entries;  // an archive disc's entries in disc order; none for an ISO disc
};

// CD-DA: 2352 bytes of 16-bit stereo per sector, 75 sectors a second.
constexpr uint32_t kAudioPregap = 150;
constexpr size_t kCdFramesPerSector = kRawSectorSize / 4;  // 588 stereo frames
constexpr uint32_t kSectorsPerSecond = 75;
// A disc past 74 minutes may not fit a CD-R; past 80 it does not.
constexpr uint32_t kDiscWarnSectors = 74 * 60 * kSectorsPerSecond;  // 333000
constexpr uint32_t kDiscMaxSectors = 80 * 60 * kSectorsPerSecond;   // 360000
// At most this many tracks on a disc, data included.
constexpr size_t kMaxDiscTracks = 99;

// `lba` as a cue sheet's mm:ss:ff (75 frames a second, from the file start).
std::string cueTime(uint32_t lba);

// Writes `bin` and a .cue next to it. `tracks` are CD-DA audio tracks
// (interleaved stereo 44100 Hz 16-bit PCM, as loadCdAudio), disc tracks 2 and
// up: after the data track's last sector (its trailing gap included) each is
// 150 zero sectors of pregap then its PCM as raw 2352-byte sectors, the last
// one zero-padded; the cue gives each "TRACK nn AUDIO" with INDEX 00 at the
// pregap and INDEX 01 at the PCM. The ISO volume space size stays the data
// track's. More than 98 tracks throw. With no tracks the image is as before.
// With no `licence`, sectors 0-15 are
// empty Form 1 data sectors. Otherwise sector i < licence.size() is
// licence[i] with its subheader kept: Form 2 EDC when sub[2] & 0x20, else
// Form 1 EDC/ECC; the rest up to 15 are blank Form 2 (subheader 00 00 20 00
// 00 00 20 00, EDC), as mkpsxiso writes LBA 12-15. At most 16 licence
// sectors are used. Throws std::runtime_error on a bad name or a write error.
DiscInfo writeDiscImage(const std::vector<DiscFile>& files, const std::string& volume, const std::filesystem::path& bin,
                        const std::vector<LicenceSector>& licence = {},
                        const std::vector<std::vector<int16_t>>& tracks = {});

// A disc of `licence` alone, for previewing the BIOS boot screen: the
// writeDiscImage image with no files (so no SYSTEM.CNF: the BIOS shows the
// licence, then stops at its shell) and the volume name LICENCE, `bin` and
// its .cue. Throws as writeDiscImage.
DiscInfo writeLicenceImage(const std::vector<LicenceSector>& licence, const std::filesystem::path& bin);

// psyqo-paths' archive key for a file name: 64-bit DJB2 (h = h * 33 ^ c from
// 5381), as psyqo's djb::hash<uint64_t>.
uint64_t archiveHash(const std::string& name);

// The sequences in an LZ4 block (token, literals, match; the last has no
// match): the turns psyqo-paths' lz4_decompress_block takes over it.
uint32_t lz4Sequences(const uint8_t* block, size_t size);

// The archive index sits here; psxsplash's archive loader reads it by LBA.
constexpr uint32_t kArchiveLba = 23;
// Zero sectors after the data, as PCSX-Redux's authoring writes: a drive
// seeking near the end of the data overshoots past it.
constexpr uint32_t kArchiveTail = 9000;

// A file in an archive disc: `name` its key as the engine asks for it
// ("scene_0.splashpack"); `stored` keeps it uncompressed (streamed files).
// `stream`: `data` is whole Mode 2 sectors as loadMovie stores them (8-byte
// subheader, 2328 bytes), written as a STREAM entry, an .STR movie.
struct ArchiveFile {
    std::string name;
    std::vector<uint8_t> data;
    bool stored = false;
    bool stream = false;
};

// A disc for psxsplash's archive loader (LOADER=archive), laid out as
// PCSX-Redux's authoring does: the licence (as writeDiscImage), the PVD at 16,
// the terminator at 17, path tables at 18-21, the root directory at 22
// (PSX.EXE and SYSTEM.CNF), then a psyqo-paths archive index ("PSX-ARC1") at
// kArchiveLba, the entries in `files` order, SYSTEM.CNF, `exe`, and
// `tail` zero sectors; then the CD-DA `tracks` and the .cue as
// writeDiscImage. Each entry's sector offset is its absolute LBA (the index
// is opened by LBA). An entry is LZ4 (block, HC) compressed and padded at its
// front to end on a sector, unless it is `stored` or that saves no sector.
// A `stream` entry is its sectors as they are, each with its own subheader,
// the index entry holding its sector count. Throws std::runtime_error when a
// stream entry is not whole sectors, a file is 2 MiB or larger, an entry is over
// 1023 sectors, the LZ4 decompression margin does not fit the header (4096
// bytes or more), a name repeats, or on a write error.
DiscInfo writeArchiveImage(const std::vector<ArchiveFile>& files, const std::vector<uint8_t>& exe,
                           const std::string& volume, const std::filesystem::path& bin,
                           const std::vector<LicenceSector>& licence = {},
                           const std::vector<std::vector<int16_t>>& tracks = {}, uint32_t tail = kArchiveTail);

// How long psxsplash's archive loader takes over a scene's files
// (SceneManager::loadScene: .loading, .vram, .spu, .splashpack). Each entry is
// read in reads of at most `chunkSectors` (FileLoaderArchive's progress
// chunks); a read costs a fixed `readMs` (command, seek, first sector) plus
// `sectorMs` a sector, at the disc's speed ([0] single, [1] double); an LZ4
// entry is then decompressed in place, `lz4UsPerByte` per byte it yields and
// `lz4UsPerSequence` per sequence. The .vram and .spu go on to VRAM and SPU
// RAM at `vramUsPerByte` and `spuUsPerByte`. A load that follows CD music
// finds the drive stopped (settleDrive stops the track) and its first read
// waits `spinUpMs` more. What InitializeScene does with the scene (Lua,
// objects, the first stream regions) is not counted.
struct ArchiveLoadModel {
    double readMs[2] = {0, 0};
    double sectorMs[2] = {1000.0 / 75, 1000.0 / 150};
    uint32_t chunkSectors = 32;
    double lz4UsPerByte = 0;
    double lz4UsPerSequence = 0;
    double vramUsPerByte = 0;
    double spuUsPerByte = 0;
    double spinUpMs[2] = {0, 0};
};
// The model's terms as measured with psxsplash in PCSX-Redux (loadtime.cpp).
const ArchiveLoadModel& measuredArchiveLoadModel();
struct ArchiveLoadCost {
    uint32_t reads = 0, sectors = 0;
    double readMs = 0, decompressMs = 0;
};
// One entry's reads and decompression; nothing for a stream entry.
ArchiveLoadCost archiveEntryLoad(const ArchiveEntryInfo& entry, bool singleSpeed,
                                 const ArchiveLoadModel& model = measuredArchiveLoadModel());
struct SceneLoadEstimate {
    int scene = 0;
    uint32_t files = 0, reads = 0, sectors = 0;
    uint64_t lz4Bytes = 0;  // decompressed
    double readMs = 0, decompressMs = 0, uploadMs = 0, totalMs = 0;
    double spinUpMs = 0;  // more, when the scene before played CD music; not in totalMs
};
// One estimate per scene with files in `entries` (by the names scene_<i>.*),
// in scene order. Other entries (movies, .geo) are left out.
std::vector<SceneLoadEstimate> estimateArchiveLoads(const std::vector<ArchiveEntryInfo>& entries, bool singleSpeed,
                                                    const ArchiveLoadModel& model = measuredArchiveLoadModel());
// "scene 1 load ~1.92 s at double speed (25 reads, 640 sectors, 1530 KB LZ4)",
// with "; +2.24 s after CD music" before the ")" when `cdMusic` (the disc has tracks).
std::string sceneLoadLine(const SceneLoadEstimate& estimate, bool singleSpeed, bool cdMusic = false);

// The image psxsplash's archive loader opens over PCdrv when there is no disc.
inline constexpr const char* kPcdrvImage = "psxsplash.bin";
// Writes dir/psxsplash.bin from a build's files (dir/scene_<i>.*, from scene
// 0 up to `scenes` or the first missing scene_<i>.splashpack): an archive
// image (writeArchiveImage, no executable, no tail) with each kind in the order
// psxsplash loads them, .geo stored, then `more` (songFiles). Written as dir/psxsplash-next.bin and
// moved over the old image, so the engine never opens half of one. Returns ""
// or what went wrong.
std::string writePcdrvImage(const std::filesystem::path& dir, size_t scenes = size_t(-1),
                            const std::vector<DiscFile>& more = {});
// Play's disc: the project's CD-DA `tracks` (DiscSettings::tracks) and
// `movies` (DiscSettings::movies, see loadMovie), paths relative to
// `projectRoot`, as an image in `dir` that Play mounts in pcsx-redux (-iso)
// while the scenes still load over PCdrv. Track 1 holds the movies as an
// archive with no scene in it (writeArchiveImage, no executable), which a
// psxsplash over PCdrv opens for Movie.Play and Movie.PlayOn; with no movies it
// is a data track with no files. The tracks follow as writeDiscImage lays them
// out, Audio.PlayCDDA(2) and up. The files are dir/playdisc.bin and
// dir/playdisc.cue (names apart from the scene files and psxsplash.bin, so
// never in the PCdrv archive). dir/playdisc.key records the files' paths,
// sizes and modification times: when they match and the image is there it is
// not written again (`written` false). With neither tracks nor movies the
// three files are removed and there is no `cue`. A track that is missing or
// does not decode leaves all the music out, a movie that is missing or is not
// a movie leaves that movie out, each with a warning ("music track N: ...",
// "movie <file>: ...") and no key, since Play then runs without them rather
// than failing.
inline constexpr const char* kPlayDiscImage = "playdisc.bin";
inline constexpr const char* kPlayDiscCue = "playdisc.cue";
inline constexpr const char* kPlayDiscKey = "playdisc.key";
struct PlayDisc {
    std::filesystem::path cue;  // empty = no disc
    bool written = false;       // false = none, or the cached one was kept
    std::vector<std::string> warnings;
};
PlayDisc writePlayDisc(const std::filesystem::path& projectRoot, const std::vector<std::string>& tracks,
                       const std::vector<std::string>& movies, const std::filesystem::path& dir);
// "Cannot replace <target>: <why>", from moving a file over `target` failing
// with `ec`. Refused access (on Windows, a file another process has open) adds
// that a previous player is probably still running: a pcsx-redux left from an editor
// that crashed holds the build's files.
std::string replaceError(const std::filesystem::path& target, const std::error_code& ec);

// A bootable disc: SYSTEM.CNF, the engine as PSX.EXE, and each scene's files
// under SCENE<i>/ as SCENE_<i>.SPK, .VRM, .SPU (and .GEO when it streams),
// where psxsplash's CD-ROM loader opens them; scene 0 is the one the game
// starts in and Lua's Scene.Load(i) opens scene i. `engine` is a
// LOADER=cdrom build; given a psxsplash with the archive loader (its only
// loader from psxsplash#133 on), this writes exportArchiveDisc's disc
// instead. The volume name is `disc.volume`, or `title` when that
// is empty (letters, digits and _ kept, upper-cased, at most 31; PSXSPLASH
// when nothing is left). `disc.licence` goes into sectors 0-15 (see
// resolveLicence and writeDiscImage); a licence that cannot be read or has a
// bad size is an error. `disc.tracks` become CD-DA tracks 2 and up (paths
// relative to `projectRoot`, decoded with loadCdAudio); one that is missing
// or cannot be decoded is the error "music track <N>: <why>" (N its disc
// track number, 2 for the first). `disc.movies` go under MOVIES/ (see
// loadMovie); one that is missing or is not a movie is the error
// "movie <file>: <why>". A disc longer than 74 minutes (333000
// sectors) is a warning naming its length in minutes; longer than 80
// (360000) is an error and no image is written. Errors land in the result;
// with more than one scene,
// each error and warning starts with its scene's index and, when `names`
// gives one, its name ("scene 1 (cave): ..."). No image is written when any
// scene fails. The stats are scene 0's. Every scene packs VRAM with `vram`
// (the app passes the project's vram.json, see readVramSettings); the cli
// passes the project's own as `disc`.
struct DiscResult {
    ExportResult exported;
    DiscInfo disc;
    std::vector<SceneLoadEstimate> loads;  // an archive disc's, at its read speed; none for an ISO disc
};
DiscResult exportDisc(const std::vector<const Scene*>& scenes, const std::filesystem::path& projectRoot,
                      const std::filesystem::path& engine, const std::filesystem::path& bin, const std::string& title,
                      const std::vector<std::string>& names = {}, const VramSettings& vram = {},
                      const DiscSettings& disc = {});
// The same disc for psxsplash's archive loader (writeArchiveImage): `engine`
// must be a build with that loader, and each scene's files go into the archive
// under their PCdrv names (scene_<i>.loading, .vram, .spu, .splashpack, .geo,
// the order the engine loads them), .geo stored so it can stream. Movies go in
// under MOVIES/: an .STR as a STREAM entry (its sectors with their
// subheaders), .SBS and .SRT as files. Settings, music, errors and warnings as
// exportDisc.
DiscResult exportArchiveDisc(const std::vector<const Scene*>& scenes, const std::filesystem::path& projectRoot,
                             const std::filesystem::path& engine, const std::filesystem::path& bin,
                             const std::string& title, const std::vector<std::string>& names = {},
                             const VramSettings& vram = {}, const DiscSettings& disc = {});
// The same for one scene, as scene 0.
DiscResult exportDisc(const Scene& scene, const std::filesystem::path& projectRoot, const std::filesystem::path& engine,
                      const std::filesystem::path& bin, const std::string& title, const VramSettings& vram = {},
                      const DiscSettings& disc = {});

// What a build over `count` scenes puts before scene `index`'s errors and
// warnings: "scene 1 (cave): " (the name only when `name` is not empty), or
// nothing when the build has one scene.
std::string sceneTag(size_t index, size_t count, const std::string& name);

}  // namespace splash
