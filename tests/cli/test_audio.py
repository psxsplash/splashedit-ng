# Encode tests/audio/*.wav with `splashpack-cli audio` at their own rate. The
# ADPCM must match tests/audio/expected/ (pcsx-redux/support's encoder), have the
# layout the engine plays (a silent lead block, the data blocks, the last one
# flagged loop end + repeat when looping, else a trap block, zero padding to 64
# bytes), and decode close to its PCM.
import glob, os, re, subprocess, wave
from support import TESTS as here


def test_audio(cli, tmp_path, check):
    tmp = str(tmp_path)

    def encode(wav, rate, loop, out):
        args = [cli, 'audio', wav, '--rate', str(rate), '-o', out] + (['--loop'] if loop else [])
        r = subprocess.run(args, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stderr.strip())
        return float(re.search(r'snr=([-0-9.]+)', r.stdout).group(1))

    def layout(samples, loop):
        # Flag byte of every 16-byte block the engine expects, padding included.
        data = (samples + 27) // 28
        f = [0] + [0] * data
        if loop and data:
            f[-1] = 0x03
        if not loop:
            f.append(0x05)
        while len(f) % 4:
            f.append(0)
        return f

    def flags(data):
        return [data[i + 1] for i in range(0, len(data), 16)]
    def samples(wav):
        return wave.open(wav).getnframes()
    wavs = sorted(glob.glob(os.path.join(here, 'audio', '*.wav')))
    assert wavs, 'no tests/audio/*.wav'
    for wav in wavs:
        base = os.path.splitext(os.path.basename(wav))[0]
        rate = wave.open(wav).getframerate()
        for loop in (0, 1):
            out = os.path.join(tmp, f'{base}-{loop}.bin')
            snr = encode(wav, rate, loop, out)
            got = open(out, 'rb').read()
            exp = open(os.path.join(here, 'audio', 'expected', f'{base}-loop{loop}.spu'), 'rb').read()
            check(f'{base} loop={loop}', got == exp, 'differs from expected/')
            check(f'{base} loop={loop} layout', flags(got) == layout(samples(wav), loop),
                  'block count or flags differ from the engine layout')
            check(f'{base} loop={loop} lead block silent', got[:16] == bytes(16))
            check(f'{base} loop={loop} SNR {snr:.1f} dB above 20', snr > 20, str(snr))
    # The comparisons must be able to fail: looped output against the one-shot files.
    if wavs:
        base = os.path.splitext(os.path.basename(wavs[0]))[0]
        rate = wave.open(wavs[0]).getframerate()
        out = os.path.join(tmp, 'neg.bin')
        encode(wavs[0], rate, 1, out)
        got = open(out, 'rb').read()
        exp = open(os.path.join(here, 'audio', 'expected', f'{base}-loop0.spu'), 'rb').read()
        check('mismatch is detected', got != exp)
        check('layout mismatch is detected', flags(got) != layout(samples(wavs[0]), 0))
        # Resampled to half rate, the ADPCM must still decode close to the PCM it
        # was encoded from.
        snr = encode(wavs[0], rate // 2, 0, out)
        check(f'half-rate SNR {snr:.1f} dB above 15', snr > 15, str(snr))
