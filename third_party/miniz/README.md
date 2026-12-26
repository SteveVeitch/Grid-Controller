# miniz 3.1.2 (vendored, story 43)

Upstream: https://github.com/richgel999/miniz, tag `3.1.2`
(commit `77d0dce8627735138c51770d1799a1ef48f2117d`).

Licence: MIT (see `LICENSE`, copied verbatim from the tag). Recorded in the
architecture spine stack table.

The two files here are the upstream amalgamation, produced by the tag's own
`CMakeLists.txt` (`-DAMALGAMATE_SOURCES=ON`) and reproduced with a script that
concatenates `miniz.h` + `miniz_common.h` + `miniz_tdef.h` + `miniz_tinfl.h` +
`miniz_zip.h` (and the four `.c` files), strips the six internal `#include
"miniz*.h"` lines, prefixes `#ifndef MINIZ_EXPORT / #define MINIZ_EXPORT /
#endif` to the header, and `#include "miniz.h"` to the source. No other bytes
were changed.

SHA-256 (line endings LF):
- `miniz.h` `afdcfc9e8987bda6470227eb077c935cb89e480782056d592c73b479df9b3d3d`
- `miniz.c` `ac31ea0be2f9df65080f94634d35a39f4763e40d4362a3480fdf4be414200cac`
- `LICENSE` `6f20fa7672b00e2e975c291df737cf227addf3ad32e36fef3fe0f416e4664d3d`

Used only by `core/project/Zip.cpp` (compiled into `gc_core` as a system
header; `MINIZ_NO_STDIO` and `MINIZ_NO_ZLIB_COMPATIBLE_NAMES` defined).
