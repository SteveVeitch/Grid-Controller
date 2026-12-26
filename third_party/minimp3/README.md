# minimp3 (vendored, story 44)

Upstream: https://github.com/lieff/minimp3, commit
`43ca0d8b20ff6a03c69de11f355364fc290c0cb7` (master at vendoring time,
2026-12-25).

Licence: CC0 1.0 Universal / public domain (the header carries the public
domain dedication; see `LICENSE`, copied verbatim from the commit). Recorded
in the architecture spine stack table.

The two files here are byte-identical to the upstream commit. minimp3 is a
single-header library: `minimp3.h` contains the implementation behind
`MINIMP3_IMPLEMENTATION`; there is no separate `minimp3.c` upstream. The one
translation unit that includes it is `core/project/audio/Mp3Reader.cpp`
(`MINIMP3_IMPLEMENTATION`, plus `MINIMP3_FLOAT_OUTPUT=1` from the
`gc_core` target so the decoder emits float samples).

SHA-256:
- `minimp3.h` `fd0653dd2fc64a508013bf1069259a1d83dd225ebbebc2971295f1249603bd4e`
- `LICENSE` `6a1ee543e5282cd9061881edf462e6fdab181f328da71fc2c9a6950a80e94d01`

Used only by `core/project/audio/Mp3Reader.cpp` (compiled as a system header
through the `third_party/minimp3` include path). The higher-level
`minimp3_ex.h` API is not vendored; the reader drives `mp3dec_init` /
`mp3dec_decode_frame` directly over its own byte span.
