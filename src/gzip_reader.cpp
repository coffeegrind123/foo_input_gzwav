// gzip_reader.cpp  -- see gzip_reader.h

#include "gzip_reader.h"

#include "miniz.h"

namespace gzwav {

const char* gz_result_string(gz_result r) {
    switch (r) {
        case gz_result::ok:             return "ok";
        case gz_result::not_compressed: return "not a gzip/zlib stream";
        case gz_result::truncated:      return "stream truncated";
        case gz_result::bad_method:     return "unsupported compression method";
        case gz_result::inflate_error:  return "corrupt DEFLATE data";
        case gz_result::crc_mismatch:   return "gzip CRC32 mismatch";
        case gz_result::size_mismatch:  return "gzip ISIZE mismatch";
        case gz_result::too_large:      return "decompressed size exceeds limit";
    }
    return "unknown error";
}

bool is_gzip_magic(const uint8_t* data, size_t size) {
    return size >= 2 && data[0] == 0x1f && data[1] == 0x8b;
}

bool is_zlib_magic(const uint8_t* data, size_t size) {
    // RFC 1950: CMF/FLG. CM (low nibble of CMF) must be 8 (deflate), the
    // 16-bit value (CMF<<8 | FLG) must be a multiple of 31, and the preset
    // dictionary bit (FLG bit 5) is not expected for these streams.
    if (size < 2) return false;
    const unsigned cmf = data[0], flg = data[1];
    if ((cmf & 0x0f) != 8) return false;
    if ((cmf >> 4) > 7) return false;             // CINFO: window <= 32K
    if (((cmf << 8) | flg) % 31 != 0) return false;
    if (flg & 0x20) return false;                 // FDICT not supported here
    return true;
}

namespace {

struct sink {
    std::vector<uint8_t>* out;
    size_t max_output;   // 0 == unlimited
    bool overflow;
};

// miniz put-buffer callback: append decoded bytes, enforcing the size cap.
int put_buf(const void* buf, int len, void* user) {
    sink* s = static_cast<sink*>(user);
    if (len < 0) return MZ_FALSE;
    const size_t add = static_cast<size_t>(len);
    if (s->max_output && s->out->size() + add > s->max_output) {
        s->overflow = true;
        return MZ_FALSE; // abort decompression
    }
    s->out->insert(s->out->end(),
                   static_cast<const uint8_t*>(buf),
                   static_cast<const uint8_t*>(buf) + add);
    return MZ_TRUE;
}

inline uint32_t read_le32(const uint8_t* p) {
    return  static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

// Parse a gzip header and return the byte offset at which the raw DEFLATE
// payload begins, or 0 on malformed input (offset is always >= 10 on success).
size_t parse_gzip_header(const uint8_t* d, size_t n, gz_result& err) {
    err = gz_result::ok;
    if (n < 18) { err = gz_result::truncated; return 0; } // 10 hdr + 8 trailer min
    if (d[2] != 8) { err = gz_result::bad_method; return 0; }
    const unsigned flg = d[3];
    size_t pos = 10; // fixed header

    if (flg & 0x04) { // FEXTRA
        if (pos + 2 > n) { err = gz_result::truncated; return 0; }
        const size_t xlen = d[pos] | (static_cast<size_t>(d[pos + 1]) << 8);
        pos += 2 + xlen;
    }
    if (flg & 0x08) { // FNAME (NUL-terminated)
        while (pos < n && d[pos] != 0) ++pos;
        ++pos; // consume the NUL
    }
    if (flg & 0x10) { // FCOMMENT (NUL-terminated)
        while (pos < n && d[pos] != 0) ++pos;
        ++pos;
    }
    if (flg & 0x02) { // FHCRC
        pos += 2;
    }
    // Need at least one payload byte plus the 8-byte trailer.
    if (pos + 8 >= n) { err = gz_result::truncated; return 0; }
    return pos;
}

} // namespace

gz_result gz_inflate(const uint8_t* data,
                     size_t size,
                     std::vector<uint8_t>& out,
                     size_t max_output) {
    out.clear();

    if (is_gzip_magic(data, size)) {
        gz_result herr;
        const size_t payload = parse_gzip_header(data, size, herr);
        if (herr != gz_result::ok) return herr;

        const size_t deflate_len = size - payload - 8; // trailer is 8 bytes
        sink s{ &out, max_output, false };
        size_t in_size = deflate_len;
        const int rc = tinfl_decompress_mem_to_callback(
            data + payload, &in_size, put_buf, &s, /*flags*/ 0);
        if (!rc) return s.overflow ? gz_result::too_large
                                   : gz_result::inflate_error;

        // Validate the gzip trailer: CRC32 then ISIZE (mod 2^32).
        const uint8_t* trailer = data + size - 8;
        const uint32_t want_crc  = read_le32(trailer);
        const uint32_t want_size = read_le32(trailer + 4);
        const uint32_t got_crc = static_cast<uint32_t>(
            mz_crc32(MZ_CRC32_INIT, out.data(), out.size()));
        if (got_crc != want_crc) return gz_result::crc_mismatch;
        if (static_cast<uint32_t>(out.size() & 0xffffffffu) != want_size)
            return gz_result::size_mismatch;
        return gz_result::ok;
    }

    if (is_zlib_magic(data, size)) {
        sink s{ &out, max_output, false };
        size_t in_size = size;
        const int rc = tinfl_decompress_mem_to_callback(
            data, &in_size, put_buf, &s,
            TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_COMPUTE_ADLER32);
        if (!rc) return s.overflow ? gz_result::too_large
                                   : gz_result::inflate_error;
        return gz_result::ok; // adler-32 verified internally by miniz
    }

    return gz_result::not_compressed;
}

} // namespace gzwav
