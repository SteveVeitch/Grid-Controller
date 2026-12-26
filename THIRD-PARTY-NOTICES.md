# Third-party notices

Grid Controller is released under the MIT License (see `LICENSE`,
`Copyright (c) 2026 Steve Veitch`). This file lists every third-party
dependency with its version, licence and location; it matches the stack table
in `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md`.

Only permissive licences are permitted: MIT / BSD / zlib / Apache-2.0 / public
domain (AGPL/GPL inadmissible, owner decision 2026-12-25).

## doctest 2.4.12 - MIT

- Source: https://github.com/doctest/doctest, tag `v2.4.12` (fetched at
  configure time by CMake `FetchContent`, linked only into the two test
  executables; not redistributed in the app).
- Licence: MIT.

```
The MIT License (MIT)

Copyright (c) 2016-2023 Viktor Kirilov

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## minimp3 - CC0 1.0 Universal (public domain)

- Source: https://github.com/lieff/minimp3, commit
  `43ca0d8b20ff6a03c69de11f355364fc290c0cb7`.
- Location: vendored under `third_party/minimp3/` (`minimp3.h`, `LICENSE`,
  `README.md`); used by `core/project/audio/Mp3Reader.cpp`.
- Licence: CC0 1.0 Universal / public domain. The full CC0 1.0 text is in
  `third_party/minimp3/LICENSE`.

## miniz 3.1.2 - MIT

- Source: https://github.com/richgel999/miniz, tag `3.1.2`, commit
  `77d0dce8627735138c51770d1799a1ef48f2117d`.
- Location: vendored under `third_party/miniz/` (`miniz.c`, `miniz.h`,
  `LICENSE`, `README.md`); used by `core/project/Zip.cpp`.
- Licence: MIT.

```
Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC

All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## stb_truetype v1.28 - MIT or public domain (dual licence)

- Source: https://github.com/nothings/stb, commit
  `21866938dc8288aec83f31bb02e655a0d3847cd7`.
- Location: vendored under `third_party/stb/stb_truetype.h`; the `ui/fw` text
  stack compiles it once via `gc_stb_truetype`.
- Licence: dual - MIT (`Copyright (c) 2017 Sean Barrett`) or public domain
  (Unlicense), at the user's choice. Both alternatives are reproduced below.

```
ALTERNATIVE A - MIT License
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

ALTERNATIVE B - Public Domain (www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.
In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain. We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors. We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

## Build and test tools (not distributed with the app)

These tools are used to build and test the project and are not linked into or
redistributed with the app:

| Tool | Version | Licence |
| --- | --- | --- |
| MSVC / Visual Studio 2022 | 14.5x | Microsoft Visual Studio licence |
| Android SDK / NDK | NDK r30 | Apache-2.0 / Android SDK terms |
| Android Gradle Plugin | 8.13.2 | Apache-2.0 |
| Gradle wrapper | 9.5.1 | Apache-2.0 (see `shells/android/gradle/wrapper/LICENSE-for-gradlewrapper.txt`) |
| CMake | 3.28 (Windows floor) / 3.31.6 (Android) | BSD-3-Clause |
| Python | 3 | PSF License |
