// wav_parser.h
//
// SDK-independent RIFF/WAVE parser and PCM->float frame decoder.
//
// Supports the formats actually emitted by real encoders:
//   * WAVE_FORMAT_PCM        (1)      : 8/16/24/32-bit integer
//   * WAVE_FORMAT_IEEE_FLOAT (3)      : 32/64-bit float
//   * WAVE_FORMAT_EXTENSIBLE (0xFFFE) : resolves to one of the above via its
//                                       SubFormat GUID, plus a channel mask
//
// The parser does not copy the audio; it references the caller-owned buffer
// (the decompressed WAV image) and converts frames to interleaved 32-bit float
// on demand. No foobar2000 dependency, so it is unit-testable on its own.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gzwav {

enum class wav_result {
    ok = 0,
    too_small,        // buffer too short to contain a header
    not_riff_wave,    // missing "RIFF"/"WAVE" tags
    no_fmt_chunk,     // "fmt " chunk absent
    no_data_chunk,    // "data" chunk absent
    bad_fmt,          // fmt chunk malformed / truncated
    unsupported,      // format tag or bit depth we do not decode
};

const char* wav_result_string(wav_result r);

enum class sample_type {
    pcm_int,      // signed (or, for 8-bit, unsigned-offset) integer PCM
    ieee_float,   // IEEE 754 float
};

struct wav_format {
    sample_type type        = sample_type::pcm_int;
    unsigned    channels    = 0;
    unsigned    sample_rate = 0;
    unsigned    bits        = 0;   // bits per sample (container width)
    unsigned    block_align = 0;   // bytes per frame (all channels)
    uint32_t    channel_mask = 0;  // WAVEFORMATEXTENSIBLE speaker mask, 0 if none
};

class wav_reader {
public:
    // Parse headers out of an in-memory WAV image. The buffer must outlive the
    // reader and any read_frames() calls.
    wav_result parse(const uint8_t* data, size_t size);

    const wav_format& format() const { return fmt_; }
    uint64_t total_frames() const { return total_frames_; }

    // Duration in seconds.
    double length_seconds() const {
        return fmt_.sample_rate ? double(total_frames_) / fmt_.sample_rate : 0.0;
    }

    // Convert up to frame_count frames starting at frame_offset into the
    // interleaved float buffer dst (must hold frame_count * channels floats).
    // Returns the number of frames actually written (fewer near end of stream).
    size_t read_frames(uint64_t frame_offset, size_t frame_count, float* dst) const;

private:
    wav_format     fmt_;
    const uint8_t* audio_ = nullptr;  // start of "data" payload
    size_t         audio_bytes_ = 0;
    size_t         frame_bytes_ = 0;
    size_t         sample_bytes_ = 0;
    uint64_t       total_frames_ = 0;
};

} // namespace gzwav
