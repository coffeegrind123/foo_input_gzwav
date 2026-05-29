// foo_input_gzwav.cpp
//
// foobar2000 input component: plays gzip-compressed RIFF/WAVE files.
//
// These appear when a web game (or any HTTP source using
// `Content-Encoding: gzip`) stores/serves a .wav asset still in its compressed
// form -- the bytes begin with the gzip magic `1f 8b` instead of `RIFF`, so the
// stock WAV decoder rejects them. This component transparently inflates the
// gzip (or zlib) container, parses the embedded WAV, and decodes its PCM /
// IEEE-float samples to foobar2000 audio_chunks.
//
// The decompression + WAV decode core (gzip_reader / wav_parser) is SDK-free
// and has been verified standalone against real assets; this file is the thin
// foobar2000 service glue.

#include "foobar2000/SDK/foobar2000.h"

#include "gzip_reader.h"
#include "wav_parser.h"

#include <vector>

namespace {

// Safety caps: refuse pathological inputs rather than exhaust memory.
constexpr t_filesize kMaxCompressedBytes  = 256ull * 1024 * 1024; // 256 MiB on disk
constexpr size_t     kMaxDecompressedBytes = 768u * 1024 * 1024;  // 768 MiB inflated
constexpr size_t     kDecodeBlockFrames    = 8192;                // frames per chunk

class input_gzwav : public input_stubs {
public:
    void open(service_ptr_t<file> p_filehint, const char* p_path,
              t_input_open_reason p_reason, abort_callback& p_abort) {
        if (p_reason == input_open_info_write)
            throw exception_io_unsupported_format(); // tagging not supported

        m_file = p_filehint;
        if (m_file.is_empty())
            filesystem::g_open_read(m_file, p_path, p_abort);

        m_stats = m_file->get_stats2_(stats2_all, p_abort);

        const t_filesize size = m_file->get_size_ex(p_abort);
        if (size == 0) throw exception_io_unsupported_format();
        if (size > kMaxCompressedBytes)
            throw exception_io_data("gzip WAV: compressed file too large");

        // Slurp the whole compressed stream; gzip is not usefully seekable.
        std::vector<uint8_t> compressed(static_cast<size_t>(size));
        m_file->reopen(p_abort);
        m_file->read_object(compressed.data(),
                            static_cast<t_size>(compressed.size()), p_abort);

        // A non-gzip/zlib file is simply not ours -- let other inputs handle it.
        if (!gzwav::is_gzip_magic(compressed.data(), compressed.size()) &&
            !gzwav::is_zlib_magic(compressed.data(), compressed.size())) {
            throw exception_io_unsupported_format();
        }

        const gzwav::gz_result gr = gzwav::gz_inflate(
            compressed.data(), compressed.size(), m_wav, kMaxDecompressedBytes);
        if (gr != gzwav::gz_result::ok) {
            if (gr == gzwav::gz_result::not_compressed)
                throw exception_io_unsupported_format();
            if (gr == gzwav::gz_result::too_large)
                throw exception_io_data("gzip WAV: decompressed stream too large");
            throw exception_io_data(
                PFC_string_formatter() << "gzip WAV: " << gzwav::gz_result_string(gr));
        }

        const gzwav::wav_result wr = m_reader.parse(m_wav.data(), m_wav.size());
        if (wr != gzwav::wav_result::ok) {
            // Decompressed fine but the payload is not a WAV we can decode --
            // hand back to the opener chain so e.g. a gzipped FLAC could match.
            if (wr == gzwav::wav_result::not_riff_wave)
                throw exception_io_unsupported_format();
            throw exception_io_data(
                PFC_string_formatter() << "gzip WAV: " << gzwav::wav_result_string(wr));
        }

        m_pos_frames = 0;
    }

    void get_info(file_info& p_info, abort_callback& /*p_abort*/) {
        const gzwav::wav_format& f = m_reader.format();
        p_info.set_length(m_reader.length_seconds());
        p_info.info_set_int("samplerate", f.sample_rate);
        p_info.info_set_int("channels", f.channels);
        p_info.info_set_int("bitspersample", f.bits);
        p_info.info_set("codec",
            f.type == gzwav::sample_type::ieee_float ? "PCM (IEEE float)" : "PCM");
        p_info.info_set("encoding", "lossless");
        p_info.info_set("container", "gzip");
        // Uncompressed PCM bitrate (what is actually decoded/played).
        const t_int64 bps =
            t_int64(f.sample_rate) * f.channels * f.bits;
        if (bps > 0) p_info.info_set_bitrate((bps + 500) / 1000);
    }

    t_filestats2 get_stats2(uint32_t /*f*/, abort_callback& /*a*/) { return m_stats; }
    t_filestats  get_file_stats(abort_callback& /*a*/) { return m_stats.to_legacy(); }

    void decode_initialize(unsigned /*p_flags*/, abort_callback& /*p_abort*/) {
        m_pos_frames = 0;
    }

    bool decode_run(audio_chunk& p_chunk, abort_callback& /*p_abort*/) {
        const gzwav::wav_format& f = m_reader.format();
        const uint64_t total = m_reader.total_frames();
        if (m_pos_frames >= total) return false;

        const size_t want = kDecodeBlockFrames;
        m_buf.resize(want * f.channels);

        const size_t got = m_reader.read_frames(m_pos_frames, want, m_buf.data());
        if (got == 0) return false;
        m_pos_frames += got;

        // wav_parser decodes to 32-bit float; foobar2000's audio_sample is
        // float on 32-bit builds but double on 64-bit builds, so convert into
        // an audio_sample buffer rather than reinterpreting the raw bytes.
        const size_t n = got * f.channels;
        m_samples.resize(n);
        for (size_t i = 0; i < n; ++i)
            m_samples[i] = static_cast<audio_sample>(m_buf[i]);

        if (f.channel_mask != 0) {
            // Honor the explicit WAVE_FORMAT_EXTENSIBLE speaker layout (the WAV
            // channel mask uses the same bit assignments as fb2k's config).
            p_chunk.set_data(m_samples.data(), got, f.channels, f.sample_rate, f.channel_mask);
        } else {
            p_chunk.set_data(m_samples.data(), got, f.channels, f.sample_rate);
        }
        return true;
    }

    void decode_seek(double p_seconds, abort_callback& /*p_abort*/) {
        const gzwav::wav_format& f = m_reader.format();
        const uint64_t total = m_reader.total_frames();
        if (p_seconds <= 0.0) { m_pos_frames = 0; return; }
        double frame = p_seconds * f.sample_rate;
        if (frame < 0) frame = 0;
        uint64_t target = static_cast<uint64_t>(frame + 0.5);
        m_pos_frames = (target > total) ? total : target;
    }

    bool decode_can_seek() { return true; } // whole stream lives in memory

    bool decode_get_dynamic_info(file_info&, double&) { return false; }
    bool decode_get_dynamic_info_track(file_info&, double&) { return false; }
    void decode_on_idle(abort_callback& p_abort) { m_file->on_idle(p_abort); }

    void retag(const file_info&, abort_callback&) {
        throw exception_io_unsupported_format(); // never reached: open() rejects info-write
    }
    void remove_tags(abort_callback&) {
        throw exception_io_unsupported_format();
    }

    static bool g_is_our_content_type(const char* /*p_content_type*/) { return false; }

    static bool g_is_our_path(const char* /*p_path*/, const char* p_extension) {
        // Web assets keep the .wav extension while still gzip-compressed; we
        // also accept the explicit .gz / .wgz / .gzw forms. Real RIFF .wav
        // files are rejected at open() time so the stock decoder wins them.
        return stricmp_utf8(p_extension, "wav") == 0 ||
               stricmp_utf8(p_extension, "gz")  == 0 ||
               stricmp_utf8(p_extension, "wgz") == 0 ||
               stricmp_utf8(p_extension, "gzw") == 0;
    }

    // Fallback decoder: let the stock WAV/other inputs try first; we pick up
    // the gzip-wrapped files they reject.
    static bool g_is_low_merit() { return true; }

    static GUID g_get_guid() {
        // {9D4B3F21-7C6A-4E88-B21F-3A550CD7E914}
        static const GUID guid = { 0x9d4b3f21, 0x7c6a, 0x4e88,
            { 0xb2, 0x1f, 0x3a, 0x55, 0x0c, 0xd7, 0xe9, 0x14 } };
        return guid;
    }
    static const char* g_get_name() { return "gzip WAV decoder"; }
    static GUID g_get_preferences_guid() { return pfc::guid_null; }

private:
    service_ptr_t<file>   m_file;
    t_filestats2          m_stats;
    std::vector<uint8_t>  m_wav;        // decompressed RIFF/WAVE image
    gzwav::wav_reader     m_reader;     // references m_wav
    std::vector<float>    m_buf;        // interleaved float scratch
    std::vector<audio_sample> m_samples; // converted to fb2k's audio_sample type
    uint64_t              m_pos_frames = 0;
};

static input_singletrack_factory_t<input_gzwav> g_input_gzwav_factory;

} // namespace

DECLARE_COMPONENT_VERSION(
    "gzip WAV decoder",
    "1.0.0",
    "Plays gzip-compressed RIFF/WAVE files.\n\n"
    "Such files occur when a web game or any HTTP source using "
    "Content-Encoding: gzip stores/serves a .wav asset still in its "
    "compressed form -- the bytes start with the gzip magic 1F 8B rather than "
    "'RIFF', so the stock WAV decoder rejects them. This component "
    "transparently inflates the gzip (or zlib) container and decodes the "
    "embedded PCM / IEEE-float audio.\n\n"
    "Supported: PCM 8/16/24/32-bit, IEEE float 32/64-bit, WAVE_FORMAT_EXTENSIBLE.\n"
    "Decompression by miniz (public domain).");

VALIDATE_COMPONENT_FILENAME("foo_input_gzwav.dll");
