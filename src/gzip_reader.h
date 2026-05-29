// gzip_reader.h
//
// SDK-independent gzip (RFC 1952) container reader.
//
// Parses the gzip header/trailer by hand and inflates the embedded raw DEFLATE
// (RFC 1951) payload using miniz. Also transparently accepts a bare zlib stream
// (RFC 1950). On success the fully decompressed bytes are returned in a caller
// supplied buffer; CRC32 and ISIZE (mod 2^32) from the gzip trailer are verified.
//
// This module deliberately has no dependency on the foobar2000 SDK so it can be
// unit-tested standalone and reused verbatim inside the input component.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gzwav {

enum class gz_result {
    ok = 0,
    not_compressed,    // magic is neither gzip (1f 8b) nor zlib (78 xx)
    truncated,         // stream ends before a required field
    bad_method,        // compression method != 8 (DEFLATE)
    inflate_error,     // DEFLATE stream is corrupt / undecodable
    crc_mismatch,      // gzip trailer CRC32 does not match decompressed data
    size_mismatch,     // gzip trailer ISIZE does not match decompressed length
    too_large,         // decompressed size exceeds the configured limit
};

const char* gz_result_string(gz_result r);

// Detection helper: returns true if the first bytes look like a gzip stream.
bool is_gzip_magic(const uint8_t* data, size_t size);

// Detection helper: returns true for a zlib (RFC 1950) stream header.
bool is_zlib_magic(const uint8_t* data, size_t size);

// Decompress a gzip or zlib stream held entirely in memory.
//
//   data/size   : the compressed bytes (the whole on-disk file).
//   out         : receives the decompressed bytes (cleared first).
//   max_output  : safety cap on the decompressed size (0 == no cap). Guards
//                 against decompression bombs; the input component passes a
//                 generous but finite limit.
//
// Returns gz_result::ok on success. For gzip input both the CRC32 and the
// ISIZE trailer are validated. zlib input has its Adler-32 checked by miniz.
gz_result gz_inflate(const uint8_t* data,
                     size_t size,
                     std::vector<uint8_t>& out,
                     size_t max_output = 0);

} // namespace gzwav
