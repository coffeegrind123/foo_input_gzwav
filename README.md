# foo_input_gzwav — gzip WAV decoder for foobar2000

[![build](https://github.com/coffeegrind123/foo_input_gzwav/actions/workflows/build.yml/badge.svg)](https://github.com/coffeegrind123/foo_input_gzwav/actions/workflows/build.yml)

A foobar2000 input component that plays **gzip-compressed RIFF/WAVE files** —
WAV audio that is still wrapped in a gzip (or zlib) stream and therefore
rejected by the stock WAV decoder.

## Quick start (Windows)

```bat
fetch-sdk.bat   :: downloads the foobar2000 SDK into src\foobar2000_SDK
build.bat       :: locates MSVC x64, builds, and installs the component
```

`build.bat` auto-loads the Visual Studio x64 toolchain (via `vswhere`), so you
can run it from any prompt — no need to open a Native Tools prompt. It produces
`build\foo_input_gzwav.dll` and copies it into
`%APPDATA%\foobar2000-v2\user-components-x64\`. Restart foobar2000 and play a
gzip-wrapped `.wav`.

> Requires Visual Studio 2022/2026 with the **Desktop development with C++**
> workload (provides `cl.exe`, CMake, etc.). The foobar2000 SDK is **not**
> bundled in this repo — `fetch-sdk.bat` pulls it; see [Building](#building) for
> details and the manual route.

## What is `firecracker_bounce1.wav`?

Despite the extension, it is **not** a plain WAV and it is **not encrypted**.
It is a single **gzip stream** (magic bytes `1F 8B`, RFC 1952) whose payload is a
standard RIFF/WAVE file:

```
firecracker_bounce1.wav   5092 bytes on disk  (gzip)
        └─ inflates to →  9662 bytes  RIFF/WAVE
                          PCM, mono, 22050 Hz, 8-bit, 9536 frames (~0.43 s)
```

gzip is exactly the compression browsers use for `Content-Encoding: gzip`. A web
game almost certainly served/stored this sound effect gzip-compressed and it was
saved with a `.wav` extension while still compressed. foobar2000's built-in WAV
reader fails because the bytes begin with `1F 8B…`, not `RIFF`. This component
inflates the container on the fly and decodes the WAV inside.

## Supported formats

Inside the gzip/zlib container, the embedded WAV may be:

- **PCM integer**: 8-bit (unsigned), 16/24/32-bit (signed)
- **IEEE float**: 32-bit and 64-bit
- **WAVE_FORMAT_EXTENSIBLE** (resolves PCM vs float via SubFormat GUID; honors
  the `dwChannelMask` speaker layout)
- Any channel count and sample rate; non-essential RIFF chunks are skipped.

The container may be **gzip** (`1F 8B`) or a bare **zlib** stream (`78 xx`). For
gzip, the trailer **CRC32** and **ISIZE** are verified; for zlib the Adler-32 is
verified by the inflater.

## Architecture

The decode core is split out as **SDK-independent C++** so it can be unit-tested
without foobar2000 and reused verbatim in the component:

| File | Responsibility |
|------|----------------|
| `src/gzip_reader.{h,cpp}` | gzip/zlib container parsing + DEFLATE inflate (miniz) + CRC/size verification |
| `src/wav_parser.{h,cpp}`  | RIFF/WAVE chunk parsing + sample→float conversion |
| `src/foo_input_gzwav.cpp` | foobar2000 `input_singletrack` glue (open / get_info / decode / seek) |
| `src/miniz.{h,c}`         | vendored [miniz](https://github.com/richgel999/miniz) 3.0.2 (public domain) — zero external link deps |
| `test/decode_test.cpp`    | standalone verification harness (builds with g++/gcc) |

Decompression happens once in `open()` into memory; the whole WAV image is kept
resident, which makes seeking O(1) and gapless playback trivial. Compressed and
decompressed sizes are bounded (256 MiB / 768 MiB) to reject decompression bombs.

The component registers as a **low-merit fallback** input and additionally
verifies the gzip/zlib magic in `open()`. This means real `RIFF` `.wav` files
are handed back to the stock decoder, while gzip-wrapped `.wav` (and explicit
`.gz` / `.wgz` / `.gzw`) files are claimed only by this component.

## Building (Windows + MSVC + foobar2000 SDK)

foobar2000 components are Windows DLLs. You need the
[foobar2000 SDK](https://www.foobar2000.org/SDK) (the modern 2.0 SDK) and Visual
Studio 2022 (toolset v143). `FB2K_SDK_DIR`/`$(Fb2kSdkDir)` must point at the SDK
root — the folder containing the `foobar2000` and `pfc` subdirectories.

### Option A — CMake (self-contained)

Compiles our sources together with the minimal SDK/PFC/component_client sources;
no prebuilt SDK libraries required.

```bat
cmake -B build -A x64 -DFB2K_SDK_DIR="C:/dev/foobar2000_SDK"
cmake --build build --config Release
```

Output: `build/Release/foo_input_gzwav.dll`.

### Option B — Visual Studio project

1. Open the official SDK solution (it builds `pfc`, `foobar2000_SDK`,
   `foobar2000_component_client`).
2. Add `foo_input_gzwav.vcxproj` to the solution.
3. On the project: **Add → Reference** → check `pfc`, `foobar2000_SDK`,
   `foobar2000_component_client`.
4. Build **x64 / Release**.

(When nested in the SDK solution, `$(Fb2kSdkDir)` resolves to `$(SolutionDir)`
automatically. Standalone, set the `FB2K_SDK` environment variable to the SDK
root.)

## Installing

- **Easiest:** foobar2000 → *File → Preferences → Components → Install…* and
  pick the built `foo_input_gzwav.dll`, then *Apply* (restarts foobar2000).
- **Manual:** copy the DLL to
  `%APPDATA%\foobar2000-v2\user-components-x64\foo_input_gzwav\foo_input_gzwav.dll`
  and restart.

Then drag `firecracker_bounce1.wav` into the playlist — it will play.

> Note: because the file keeps a `.wav` extension, the stock decoder is tried
> first and rejects it; this component then decodes it. If you prefer an
> unambiguous extension you can rename to `firecracker_bounce1.wav.gz` — the
> component matches `.gz` too.

## Verifying the decode core (no foobar2000 needed)

The gzip + WAV core can be built and run on any platform to confirm correctness
against a real file:

```sh
gcc  -std=c11   -O2 -c src/miniz.c -o miniz.o
g++  -std=c++17 -O2 test/decode_test.cpp src/gzip_reader.cpp src/wav_parser.cpp miniz.o -o decode_test

# inflate and compare byte-for-byte against `gunzip`, then decode every frame:
gunzip -c firecracker_bounce1.wav > reference.wav
./decode_test firecracker_bounce1.wav reference.wav
```

Expected output for the bundled asset:

```
inflate          : ok (9662 bytes)
vs gunzip ref    : BYTE-IDENTICAL (ref 9662 bytes)
format           : PCM int 8-bit, 1 ch, 22050 Hz, blockalign 1, mask 0x0
frames           : 9536  (0.4325 s)
decoded frames   : 9536
peak amplitude   : 1.000000
RESULT           : PASS
```

## License

Component code: use as you wish. Vendored `miniz` is public domain (see header).
