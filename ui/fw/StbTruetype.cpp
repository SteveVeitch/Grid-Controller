// Story 45 (Epic 3 P3): the single translation unit that compiles the vendored
// stb_truetype implementation. Shared by gc_ui and the story-41 spike card via
// the gc_stb_truetype library so the symbols exist exactly once per binary.
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
