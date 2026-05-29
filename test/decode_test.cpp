// decode_test.cpp
//
// Standalone verification of the gzip+wav decode core (no foobar2000 SDK).
// Usage: decode_test <gzipped-wav> [<expected-plain-wav>]
//
//   1. Inflates the gzip/zlib container.
//   2. If a plain reference WAV is given, asserts the inflated bytes are
//      byte-identical to it (i.e. matches `gunzip`).
//   3. Parses the WAV and prints the decoded format.
//   4. Decodes every frame to float and prints peak / RMS / frame count.

#include "../src/gzip_reader.h"
#include "../src/wav_parser.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

static bool read_file(const char* path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? size_t(n) : 0);
    bool ok = (n <= 0) || std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <gzipped-wav> [<plain-wav-ref>]\n", argv[0]);
        return 2;
    }

    std::vector<uint8_t> raw;
    if (!read_file(argv[1], raw)) {
        std::fprintf(stderr, "cannot read %s\n", argv[1]);
        return 2;
    }
    std::printf("input            : %s (%zu compressed bytes)\n", argv[1], raw.size());
    std::printf("gzip magic       : %s\n",
                gzwav::is_gzip_magic(raw.data(), raw.size()) ? "yes" : "no");

    std::vector<uint8_t> wav;
    gzwav::gz_result gr = gzwav::gz_inflate(raw.data(), raw.size(), wav,
                                            64 * 1024 * 1024);
    std::printf("inflate          : %s (%zu bytes)\n",
                gzwav::gz_result_string(gr), wav.size());
    if (gr != gzwav::gz_result::ok) return 1;

    if (argc >= 3) {
        std::vector<uint8_t> ref;
        if (!read_file(argv[2], ref)) {
            std::fprintf(stderr, "cannot read reference %s\n", argv[2]);
            return 2;
        }
        bool identical = (ref == wav);
        std::printf("vs gunzip ref    : %s (ref %zu bytes)\n",
                    identical ? "BYTE-IDENTICAL" : "*** MISMATCH ***", ref.size());
        if (!identical) return 1;
    }

    gzwav::wav_reader rd;
    gzwav::wav_result wr = rd.parse(wav.data(), wav.size());
    std::printf("wav parse        : %s\n", gzwav::wav_result_string(wr));
    if (wr != gzwav::wav_result::ok) return 1;

    const auto& fmt = rd.format();
    std::printf("format           : %s %u-bit, %u ch, %u Hz, blockalign %u, mask 0x%X\n",
                fmt.type == gzwav::sample_type::ieee_float ? "IEEE float" : "PCM int",
                fmt.bits, fmt.channels, fmt.sample_rate, fmt.block_align,
                fmt.channel_mask);
    std::printf("frames           : %llu  (%.4f s)\n",
                (unsigned long long)rd.total_frames(), rd.length_seconds());

    // Decode the whole stream in blocks and accumulate stats.
    const size_t BLOCK = 4096;
    std::vector<float> buf(BLOCK * fmt.channels);
    double sumsq = 0.0;
    float peak = 0.0f;
    uint64_t produced = 0;
    uint64_t pos = 0;
    for (;;) {
        size_t got = rd.read_frames(pos, BLOCK, buf.data());
        if (got == 0) break;
        size_t samples = got * fmt.channels;
        for (size_t i = 0; i < samples; ++i) {
            float a = std::fabs(buf[i]);
            if (a > peak) peak = a;
            sumsq += double(buf[i]) * buf[i];
        }
        produced += got;
        pos += got;
    }
    double rms = produced ? std::sqrt(sumsq / (produced * fmt.channels)) : 0.0;
    std::printf("decoded frames   : %llu\n", (unsigned long long)produced);
    std::printf("peak amplitude   : %.6f\n", peak);
    std::printf("rms amplitude    : %.6f\n", rms);

    bool ok = produced == rd.total_frames() && peak <= 1.0001f;
    std::printf("RESULT           : %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
