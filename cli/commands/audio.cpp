#include <bit>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <vector>
#include <string>

#include "luacompile.hh"
#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "player.hh"
#include "webexport.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"

#include "../common.h"
#include "../parser.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

static void writeWav16(const std::string& path, const std::vector<int16_t>& pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    uint32_t bytes = uint32_t(pcm.size() * 2);
    f.write("RIFF", 4);
    u32(36 + bytes);
    f.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(1);
    u32(uint32_t(rate));
    u32(uint32_t(rate) * 2);
    u16(2);
    u16(16);
    f.write("data", 4);
    u32(bytes);
    f.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(bytes));
}

int cmdAudio(int argc, char** argv) {
    Parser p("audio", "Encodes one clip the way export does and prints its SNR against the source.");
    args::Positional<std::string> inArg(p.args, "in", "the clip (WAV, AIFF, MP3, Ogg Vorbis or FLAC)");
    args::ValueFlag<std::string> outArg(p.args, "out.adpcm", "the SPU-ADPCM file to write", {'o'});
    args::ValueFlag<std::string> rateArg(p.args, "hz", "the sample rate to encode at (default 22050)", {"rate"});
    args::Flag loopArg(p.args, "loop", "encodes the clip to loop", {"loop"});
    args::Flag trimArg(p.args, "trim", "trims the leading silence", {"trim"});
    args::ValueFlag<std::string> pcmArg(p.args, "src.wav",
                                        "writes the 16-bit mono WAV the encoder starts from, before resampling", {"pcm"});
    args::ValueFlag<std::string> decodedArg(p.args, "out.wav", "writes the decoded ADPCM as a WAV", {"decoded"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::string in = args::get(inArg), out = args::get(outArg), pcmOut = args::get(pcmArg),
                      decodedOut = args::get(decodedArg);
    const int rate = rateArg ? std::atoi(args::get(rateArg).c_str()) : 22050;
    const bool loop = loopArg, trim = trimArg;
    if (in.empty() || out.empty() || rate <= 0) return usage();
    try {
        splash::MonoAudio src = splash::loadAudioMono(in);
        if (trim) splash::trimLeadingSilence(src);
        if (!pcmOut.empty()) writeWav16(pcmOut, splash::toPcm16(src.samples), src.rate);
        splash::MonoAudio res = splash::resample(src, rate);
        std::vector<int16_t> pcm = splash::toPcm16(res.samples);
        std::vector<uint8_t> adpcm = splash::encodeSpuAdpcm(pcm, loop);
        std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(adpcm.data()),
                                                   std::streamsize(adpcm.size()));
        // SNR of the decoded ADPCM against the PCM it was encoded from
        // (skipping the leading silent block).
        std::vector<int16_t> dec = splash::decodeSpuAdpcm(adpcm);
        double sig = 0, err = 0;
        for (size_t i = 0; i < pcm.size() && i + 28 < dec.size(); i++) {
            double d = double(dec[i + 28]) - double(pcm[i]);
            sig += double(pcm[i]) * pcm[i];
            err += d * d;
        }
        if (!decodedOut.empty()) writeWav16(decodedOut, dec, rate);
        std::printf("%s rate=%d->%d samples=%zu bytes=%zu snr=%.2f\n", in.c_str(), src.rate, rate, pcm.size(),
                    adpcm.size(), err > 0 ? 10 * std::log10(sig / err) : 999.0);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
