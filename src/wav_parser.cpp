// wav_parser.cpp  -- see wav_parser.h

#include "wav_parser.h"

#include <cstring>

namespace gzwav {

const char* wav_result_string(wav_result r) {
    switch (r) {
        case wav_result::ok:            return "ok";
        case wav_result::too_small:     return "buffer too small";
        case wav_result::not_riff_wave: return "not a RIFF/WAVE file";
        case wav_result::no_fmt_chunk:  return "missing fmt chunk";
        case wav_result::no_data_chunk: return "missing data chunk";
        case wav_result::bad_fmt:       return "malformed fmt chunk";
        case wav_result::unsupported:   return "unsupported WAV format";
    }
    return "unknown error";
}

namespace {

inline uint16_t rd16(const uint8_t* p) {
    return uint16_t(p[0] | (uint16_t(p[1]) << 8));
}
inline uint32_t rd32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline bool tag_eq(const uint8_t* p, const char* t) {
    return p[0] == uint8_t(t[0]) && p[1] == uint8_t(t[1]) &&
           p[2] == uint8_t(t[2]) && p[3] == uint8_t(t[3]);
}

constexpr uint16_t WAVE_FORMAT_PCM        = 0x0001;
constexpr uint16_t WAVE_FORMAT_IEEE_FLOAT = 0x0003;
constexpr uint16_t WAVE_FORMAT_EXTENSIBLE = 0xFFFE;

} // namespace

wav_result wav_reader::parse(const uint8_t* data, size_t size) {
    fmt_ = wav_format{};
    audio_ = nullptr;
    audio_bytes_ = frame_bytes_ = sample_bytes_ = 0;
    total_frames_ = 0;

    if (size < 12) return wav_result::too_small;
    if (!tag_eq(data, "RIFF") || !tag_eq(data + 8, "WAVE"))
        return wav_result::not_riff_wave;

    bool have_fmt = false, have_data = false;
    uint16_t fmt_tag = 0;

    // Walk the chunk list. Each chunk: id(4) size(4) body(size) [pad to even].
    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t* id = data + pos;
        const uint32_t csize = rd32(data + pos + 4);
        const size_t body = pos + 8;
        // Clamp to the buffer so a bogus size cannot read out of bounds.
        const size_t avail = (body <= size) ? (size - body) : 0;
        const size_t clen = (csize <= avail) ? csize : avail;

        if (tag_eq(id, "fmt ")) {
            if (clen < 16) return wav_result::bad_fmt;
            const uint8_t* f = data + body;
            fmt_tag              = rd16(f + 0);
            fmt_.channels        = rd16(f + 2);
            fmt_.sample_rate     = rd32(f + 4);
            fmt_.block_align     = rd16(f + 12);
            fmt_.bits            = rd16(f + 14);

            if (fmt_tag == WAVE_FORMAT_EXTENSIBLE) {
                if (clen < 40) return wav_result::bad_fmt; // 18 + cbSize(22)
                const uint16_t valid_bits = rd16(f + 18); (void)valid_bits;
                fmt_.channel_mask = rd32(f + 20);
                const uint16_t sub = rd16(f + 24); // first 2 bytes of SubFormat GUID
                fmt_tag = sub;
            }

            switch (fmt_tag) {
                case WAVE_FORMAT_PCM:        fmt_.type = sample_type::pcm_int;    break;
                case WAVE_FORMAT_IEEE_FLOAT: fmt_.type = sample_type::ieee_float; break;
                default: return wav_result::unsupported;
            }
            have_fmt = true;
        } else if (tag_eq(id, "data")) {
            audio_ = data + body;
            audio_bytes_ = clen;
            have_data = true;
        }

        // Advance, honoring the RIFF even-byte padding rule.
        size_t advance = csize + (csize & 1u);
        if (advance == 0) advance = 1; // never stall on a zero-size chunk
        if (body + advance < body) break; // overflow guard
        pos = body + advance;
    }

    if (!have_fmt)  return wav_result::no_fmt_chunk;
    if (!have_data) return wav_result::no_data_chunk;

    // Validate the decoded format.
    if (fmt_.channels == 0 || fmt_.channels > 256) return wav_result::unsupported;
    if (fmt_.sample_rate == 0) return wav_result::unsupported;

    if (fmt_.type == sample_type::pcm_int) {
        if (fmt_.bits != 8 && fmt_.bits != 16 &&
            fmt_.bits != 24 && fmt_.bits != 32)
            return wav_result::unsupported;
    } else { // ieee_float
        if (fmt_.bits != 32 && fmt_.bits != 64)
            return wav_result::unsupported;
    }

    sample_bytes_ = fmt_.bits / 8;
    const size_t natural_frame = size_t(fmt_.channels) * sample_bytes_;
    // Trust block_align only if it matches the natural frame size; some files
    // store a bogus value.
    frame_bytes_ = (fmt_.block_align == natural_frame) ? fmt_.block_align
                                                       : natural_frame;
    if (frame_bytes_ == 0) return wav_result::unsupported;

    total_frames_ = audio_bytes_ / frame_bytes_;
    return wav_result::ok;
}

namespace {

// Decode one little-endian sample of the given format into a float in [-1, 1].
inline float decode_sample(const uint8_t* p, sample_type type, unsigned bits) {
    if (type == sample_type::ieee_float) {
        if (bits == 32) {
            uint32_t u = rd32(p);
            float f;
            std::memcpy(&f, &u, sizeof(f));
            return f;
        } else { // 64-bit double
            uint64_t u = 0;
            for (int i = 0; i < 8; ++i) u |= uint64_t(p[i]) << (8 * i);
            double d;
            std::memcpy(&d, &u, sizeof(d));
            return float(d);
        }
    }
    // Integer PCM.
    switch (bits) {
        case 8: // WAV 8-bit is unsigned, midpoint 128
            return (int(p[0]) - 128) / 128.0f;
        case 16: {
            int16_t v = int16_t(rd16(p));
            return v / 32768.0f;
        }
        case 24: {
            int32_t v = int32_t(p[0]) | (int32_t(p[1]) << 8) | (int32_t(p[2]) << 16);
            if (v & 0x00800000) v |= int32_t(0xFF000000); // sign-extend
            return v / 8388608.0f;
        }
        case 32: {
            int32_t v = int32_t(rd32(p));
            return float(v / 2147483648.0);
        }
    }
    return 0.0f;
}

} // namespace

size_t wav_reader::read_frames(uint64_t frame_offset, size_t frame_count,
                               float* dst) const {
    if (!audio_ || frame_offset >= total_frames_) return 0;

    uint64_t avail = total_frames_ - frame_offset;
    size_t n = (frame_count < avail) ? frame_count : size_t(avail);

    const unsigned ch = fmt_.channels;
    const unsigned bits = fmt_.bits;
    const sample_type type = fmt_.type;
    const uint8_t* base = audio_ + size_t(frame_offset) * frame_bytes_;

    for (size_t f = 0; f < n; ++f) {
        const uint8_t* frame = base + f * frame_bytes_;
        for (unsigned c = 0; c < ch; ++c) {
            *dst++ = decode_sample(frame + c * sample_bytes_, type, bits);
        }
    }
    return n;
}

} // namespace gzwav
