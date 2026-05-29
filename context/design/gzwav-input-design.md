# Design: foo_input_gzwav

## 1. Problem / file format analysis

The triggering asset, `firecracker_bounce1.wav`, is mislabeled. Forensics:

```
$ file firecracker_bounce1.wav
  gzip compressed data, from Unix, original size modulo 2^32 9662
$ gunzip -c firecracker_bounce1.wav | file -
  RIFF (little-endian) data, WAVE audio, Microsoft PCM, 8 bit, mono 22050 Hz
```

- On-disk: a single **gzip stream** (RFC 1952), `1F 8B 08 00 …`, FLG=0, OS=Unix.
- Payload: standard **RIFF/WAVE**, `fmt ` tag = 0x0001 (PCM), 1 ch, 22050 Hz,
  8-bit; `data` = 9536 bytes ⇒ 9536 frames ⇒ ~0.4325 s.

It is **not encrypted**. The "encrypted" impression comes from gzip being the
same codec browsers use for `Content-Encoding: gzip`; a web game served/stored
the SFX compressed and it was saved with a `.wav` extension while still gzipped.
foobar2000's stock WAV reader requires a leading `RIFF`, so it rejects the file.

## 2. Goal

A foobar2000 input component that transparently plays gzip- (and zlib-) wrapped
WAV files, decoding the embedded PCM/float audio — feature-complete for the WAV
variants real encoders emit, not just the one 8-bit mono sample.

## 3. Module decomposition

The decode logic is deliberately **decoupled from the foobar2000 SDK** so it is
testable on any platform and reusable:

```
gzip_reader  ──▶ wav_parser ──▶ foo_input_gzwav (SDK glue)
 (miniz)         (RIFF/PCM)       (input_singletrack)
```

- **gzip_reader**: validates gzip/zlib magic, parses the gzip header by hand
  (optional FEXTRA/FNAME/FCOMMENT/FHCRC fields), raw-inflates the DEFLATE payload
  via miniz `tinfl_decompress_mem_to_callback`, and verifies the gzip trailer
  (CRC32 + ISIZE) or the zlib Adler-32. A configurable `max_output` cap aborts
  decompression bombs mid-stream (the put-buf callback refuses to overflow).
- **wav_parser**: walks RIFF chunks (honoring even-byte padding and clamping
  bogus chunk sizes to the buffer), decodes `fmt ` including
  `WAVE_FORMAT_EXTENSIBLE`, and converts frames to interleaved 32-bit float on
  demand. All multi-byte reads are explicit little-endian, so the parser is
  endian-correct and does no unaligned `reinterpret_cast`.
- **foo_input_gzwav**: implements the `input_singletrack` contract.

## 4. Why decompress fully into memory

gzip/DEFLATE is not randomly seekable without an index. Rather than build a
seek index or re-inflate-and-skip on every `decode_seek`, `open()` inflates the
whole stream once into a buffer that the `wav_reader` references. Consequences:

- `decode_seek` / `decode_can_seek` are O(1) and exact — important for gapless
  and for scrubbing short SFX.
- Memory cost = decompressed size. These assets are tiny; for safety the design
  still bounds compressed input to 256 MiB and decompressed output to 768 MiB
  and fails cleanly (`exception_io_data`) beyond that.

This is the right trade for container-wrapped audio assets; it is not a
simplification of features (every PCM/float WAV variant and full seeking are
supported).

## 5. foobar2000 integration model

- Registered via `input_singletrack_factory_t<input_gzwav>` (one track/file).
- **Detection**: `g_is_our_path` matches `.wav`, `.gz`, `.wgz`, `.gzw`. Because
  `.wav` is also owned by the stock decoder, the component declares itself
  **low merit** (`g_is_low_merit() → true`) so the stock decoder is attempted
  first. `open()` then verifies the gzip/zlib magic and throws
  `exception_io_unsupported_format` for anything else, so:
  - real `RIFF` `.wav` → stock decoder wins; we decline.
  - gzip-wrapped `.wav` → stock decoder throws; we decode it.
  - gzip whose payload is not WAV → we inflate, `wav_parser` declines, we throw
    `unsupported_format` so e.g. a future gzipped-FLAC input could match.
- **Output**: `audio_chunk::set_data(...)` in 32-bit float; when a
  `WAVE_FORMAT_EXTENSIBLE` channel mask is present it is passed through via the
  5-arg `set_data` overload (the WAV speaker mask shares fb2k's channel bit
  layout). Block size 8192 frames/chunk.
- **Stats/info**: `get_stats2(stats2_all)` from the on-disk (compressed) file;
  `get_info` reports the decoded PCM samplerate/channels/bit depth, a `gzip`
  container tag, lossless encoding, and the uncompressed PCM bitrate.
- **Tagging**: not supported (`retag_*` / info-write throw
  `exception_io_unsupported_format`).

## 6. Dependency choice: vendored miniz

miniz 3.0.2 is vendored (`src/miniz.{h,c}`, public domain) instead of linking
zlib, so the Windows DLL has **zero external link dependencies**. `miniz.c`
compiles as C (both MSVC and the Linux test build treat the `.c` extension as
C, avoiding the C++ tentative-definition issue in the amalgamation). We use
miniz's raw `tinfl` inflate and `mz_crc32`; the gzip framing is parsed by us.

## 7. Verification

`test/decode_test.cpp` builds with gcc/g++ (no SDK) and was run against the real
asset: inflate output is **byte-identical to `gunzip`**, the WAV parses as
PCM 8-bit/mono/22050, all 9536 frames decode (peak 1.0, RMS 0.22). Error paths
were exercised too: a plain WAV → `not_compressed`; a flipped payload byte →
`CRC32 mismatch`; a truncated stream → `corrupt DEFLATE`. The SDK glue was
validated method-by-method against the published SDK headers (`input_impl.h`,
`file.h`, `audio_chunk.h`, `filesystem.h`, `exception_io.h`).
