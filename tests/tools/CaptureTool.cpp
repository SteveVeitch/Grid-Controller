// Story 40 (Epic 3): pre-cutover behaviour fixtures.
//
// An opt-in tool, NOT a ctest. With the toolkit still linked it writes the
// behaviours the Epic-3 replacements must reproduce into tests/fixtures/epic3/:
// text formatting, JSON bytes, SHA-256 digests, zip writes and reads, XML
// parses, and audio decode + resample PCM.
//
// Usage: gc_capture_epic3 <output-dir>
//
// Regenerate from the last commit with the toolkit still linked (e944b89):
//   build\gc_capture_epic3.exe tests\fixtures\epic3
// Running it twice must produce byte-identical files (AC3).

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include "Constants.h"
#include "project/Container.h"
#include "project/GuardedDecode.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "base/String.h"
#include "base/Time.h"
#include "ToolkitTextBridge.h"

namespace
{
namespace fs = std::filesystem;

//==============================================================================
// Small output helpers (binary writes: no CRLF translation on Windows).
//==============================================================================

void writeText (const fs::path& path, const std::string& text)
{
    fs::create_directories (path.parent_path());
    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    out.write (text.data(), (std::streamsize) text.size());
    if (! out)
        throw std::runtime_error ("write failed: " + path.string());
}

void writeBytes (const fs::path& path, const void* data, const std::size_t size)
{
    fs::create_directories (path.parent_path());
    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    if (size > 0)
        out.write (static_cast<const char*> (data), (std::streamsize) size);
    if (! out)
        throw std::runtime_error ("write failed: " + path.string());
}

std::string utf8 (const gc::String& s)
{
    return s.toStdString();
}

std::string utf8 (const gc::ToolkitString& s)
{
    return gc::fromToolkitText (s).toStdString();
}

std::string hexOf (const void* data, const std::size_t size)
{
    static const char* digits = "0123456789abcdef";
    const auto* bytes = static_cast<const std::uint8_t*> (data);
    std::string out;
    out.reserve (size * 2);
    for (std::size_t i = 0; i < size; ++i)
    {
        out.push_back (digits[bytes[i] >> 4]);
        out.push_back (digits[bytes[i] & 0x0f]);
    }
    return out;
}

std::string escapeForTsv (const std::string& s)
{
    std::string out;
    for (const unsigned char c : s)
    {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20 || c == 0x7f)
        {
            char buf[8];
            std::snprintf (buf, sizeof buf, "\\x%02x", (unsigned) c);
            out += buf;
        }
        else
        {
            out.push_back (static_cast<char> (c));
        }
    }
    return out;
}

//==============================================================================
// 1. Text formatting (D40-b set 1)
//==============================================================================

void captureTextFormatting (const fs::path& out)
{
    std::string text;

    const auto add = [&text] (const std::string& key, const gc::String& value)
    {
        text += key;
        text += '\t';
        text += escapeForTsv (value.toStdString());
        text += '\n';
    };

    // --- integers of every width, through the matching String constructor -
    {
        const std::int8_t values[] = { -128, -1, 0, 1, 127 };
        for (const auto v : values)
            add ("String(int) from int8 " + std::to_string (static_cast<int> (v)),
                 gc::String (static_cast<int> (v)));
    }
    {
        const std::uint8_t values[] = { 0, 1, 127, 128, 255 };
        for (const auto v : values)
            add ("String(unsigned int) from uint8 " + std::to_string (static_cast<unsigned> (v)),
                 gc::String (static_cast<unsigned int> (v)));
    }
    {
        const std::int16_t values[] = { -32768, -1, 0, 1, 32767 };
        for (const auto v : values)
            add ("String(int) from int16 " + std::to_string (static_cast<int> (v)),
                 gc::String (static_cast<int> (v)));
    }
    {
        const std::uint16_t values[] = { 0, 1, 65535 };
        for (const auto v : values)
            add ("String(unsigned int) from uint16 " + std::to_string (static_cast<unsigned> (v)),
                 gc::String (static_cast<unsigned int> (v)));
    }
    {
        const std::int32_t values[] = { std::numeric_limits<std::int32_t>::min(), -1, 0, 1,
                                        std::numeric_limits<std::int32_t>::max() };
        for (const auto v : values)
        {
            add ("String(int) from int32 " + std::to_string (static_cast<int> (v)),
                 gc::String (static_cast<int> (v)));
            add ("String(int64) from int32 " + std::to_string (static_cast<int> (v)),
                 gc::String (static_cast<std::int64_t> (v)));
        }
    }
    {
        const std::uint32_t values[] = { 0, 1, 2147483648u, std::numeric_limits<std::uint32_t>::max() };
        for (const auto v : values)
        {
            add ("String(unsigned int) from uint32 " + std::to_string (static_cast<unsigned> (v)),
                 gc::String (static_cast<unsigned int> (v)));
            add ("String(uint64) from uint32 " + std::to_string (static_cast<unsigned> (v)),
                 gc::String (static_cast<std::uint64_t> (v)));
        }
    }
    {
        const std::int64_t values[] = { std::numeric_limits<std::int64_t>::min(), -1000000000000LL, -1, 0, 1,
                                       1000000000000LL, std::numeric_limits<std::int64_t>::max() };
        for (const auto v : values)
            add ("String(int64) " + std::to_string (v), gc::String (v));
    }
    {
        const std::uint64_t values[] = { 0, 1, 1000000000000ULL, std::numeric_limits<std::uint64_t>::max() };
        for (const auto v : values)
            add ("String(uint64) " + std::to_string (v), gc::String (v));
    }

    // --- doubles: default text, fixed decimal places, scientific -------
    {
        const std::vector<std::pair<std::string, double>> values {
            { "0.0", 0.0 },
            { "-0.0", -0.0 },
            { "1.0", 1.0 },
            { "-1.0", -1.0 },
            { "0.5", 0.5 },
            { "-0.5", -0.5 },
            { "0.1", 0.1 },
            { "-0.1", -0.1 },
            { "1/3", 1.0 / 3.0 },
            { "-2/3", -2.0 / 3.0 },
            { "pi", 3.141592653589793 },
            { "123456.789", 123456.789 },
            { "1e-9", 1e-9 },
            { "1e-30", 1e-30 },
            { "1e-300", 1e-300 },
            { "1e20", 1e20 },
            { "1e300", 1e300 },
            { "min-normal", 2.2250738585072014e-308 },
            { "max-double", 1.7976931348623157e308 },
            { "0.1+0.2", 0.1 + 0.2 },
            { "0.30000000000000004", 0.30000000000000004 },
            { "2^53+1", 9007199254740993.0 },
            { "1000000.0", 1000000.0 },
            { "123456789012345.0", 123456789012345.0 },
            { "-1.5e-7", -1.5e-7 },
            { "1.5e-7", 1.5e-7 },
            { "2.5e-7", 2.5e-7 },
            { "float(0.1)", static_cast<double> (0.1f) },
            { "float(1/3)", static_cast<double> (1.0f / 3.0f) },
        };

        for (const auto& entry : values)
        {
            add ("String(double) " + entry.first, gc::String (entry.second));
            add ("String(double,0) " + entry.first, gc::String (entry.second, 0));
            add ("String(double,2) " + entry.first, gc::String (entry.second, 2));
            add ("String(double,17) " + entry.first, gc::String (entry.second, 17));
            add ("String(double,2,true) " + entry.first, gc::String (entry.second, 2, true));
        }
    }

    // --- formatted: the specifier shapes the project actually uses ------
    {
        add ("formatted %03d 7", gc::String::formatted ("%03d", 7));
        add ("formatted %03d -7", gc::String::formatted ("%03d", -7));
        add ("formatted %d -42", gc::String::formatted ("%d", -42));
        add ("formatted %02d:%02d.%03d", gc::String::formatted ("%02d:%02d.%03d", 1, 2, 9));
        add ("formatted %02d:%02d.%03d carry", gc::String::formatted ("%02d:%02d.%03d", 59, 59, 999));
        add ("formatted %.1f 120.0", gc::String::formatted ("%.1f", 120.0));
        add ("formatted %.1fkHz 44.1", gc::String::formatted ("%.1fkHz", 44.1));
        add ("formatted %.1f BPM 120.0", gc::String::formatted ("%.1f BPM", 120.0));
        add ("formatted %.2f 0.0", gc::String::formatted ("%.2f", 0.0));
        add ("formatted %.2f -0.005", gc::String::formatted ("%.2f", -0.005));
        add ("formatted %.2f 2.675", gc::String::formatted ("%.2f", 2.675));
        add ("formatted %.3f 1.23456", gc::String::formatted ("%.3f", 1.23456));
        add ("formatted %.10f 0.1", gc::String::formatted ("%.10f", 0.1));
        add ("formatted %g 0.0001234", gc::String::formatted ("%g", 0.0001234));
        add ("formatted %g 120000.0", gc::String::formatted ("%g", 120000.0));
        add ("formatted %g 44100.0", gc::String::formatted ("%g", 44100.0));
        add ("formatted %g 0.00000441", gc::String::formatted ("%g", 0.00000441));
        add ("formatted %lld big", gc::String::formatted ("%lld", static_cast<long long> (9007199254740993LL)));
        add ("formatted %lld negative", gc::String::formatted ("%lld", static_cast<long long> (-9007199254740993LL)));
        add ("formatted %x 255", gc::String::formatted ("%x", 255u));
        add ("formatted %X 255", gc::String::formatted ("%X", 255u));
        add ("formatted %08X 255", gc::String::formatted ("%08X", 255u));
        add ("formatted %u max", gc::String::formatted ("%u", 4294967295u));
        add ("formatted %5d 42", gc::String::formatted ("%5d", 42));
        add ("formatted %-5d 42", gc::String::formatted ("%-5d|", 42));
        add ("formatted %+d 5", gc::String::formatted ("%+d", 5));
        add ("formatted percent 100%%", gc::String::formatted ("100%%"));
        add ("formatted percent %d%%", gc::String::formatted ("%d%%", 50));
        add ("formatted %d.%03d BPM", gc::String::formatted ("%d.%03d BPM", 120, 500));
        add ("formatted %d / %d files", gc::String::formatted ("%d / %d files", 3, 10));
        add ("formatted frames line",
             gc::String::formatted ("%lld frames @%gHz %dch - dropped %lld",
                                      static_cast<long long> (48000LL), 44100.0, 2,
                                      static_cast<long long> (0LL)));
    }

    // --- hex of bytes / integers ----------------------------------------
    {
        const std::int64_t values[] = { 0, 1, -1, 255, 9007199254740993LL };
        for (const auto v : values)
            add ("toHexString(int64) " + std::to_string (v), gc::String::toHexString (v));

        add ("toHexString(uint64) max",
             gc::String::toHexString (static_cast<std::uint64_t> (0xFFFFFFFFFFFFFFFFULL)));

        const std::uint8_t bytes[] = { 0x00, 0x0f, 0x10, 0xff, 0xde, 0xad, 0xbe, 0xef };
        add ("toHexString(void*,8,1)", gc::String::toHexString (static_cast<const void*> (bytes), 8, 1));
        add ("toHexString(void*,8,2)", gc::String::toHexString (static_cast<const void*> (bytes), 8, 2));
        add ("toHexString(void*,8,4)", gc::String::toHexString (static_cast<const void*> (bytes), 8, 4));
    }

    writeText (out / "text" / "formatting.tsv", text);
}

//==============================================================================
// Story 42 additions: String hashing and Path lexical rules. Recorded before
// any story-42 substitution, while the toolkit still provides the strings.
//==============================================================================

void captureHashing (const fs::path& out)
{
    std::string text;
    const auto add = [&text] (const std::string& key, const gc::String& value)
    {
        text += key;
        text += '\t';
        text += std::to_string (value.hashCode64());
        text += '\t';
        text += std::to_string (static_cast<std::uint32_t> (static_cast<std::uint32_t> (value.hashCode())));
        text += '\n';
    };

    add ("empty", gc::String());
    add ("A", "A");
    add ("ab", "ab");
    add ("hello", "hello");
    add ("Kick One", "Kick One");
    add ("Project-1.gcp", "Project-1.gcp");
    add ("0", "0");
    add ("123", "123");
    add ("windows-path", "C:\\Users\\steve\\AppData\\Roaming\\GridController\\projects\\Project-1.gcp");
    add ("posix-path", "/data/user/0/uk.steveveitch.gridcontroller/files/projects/Project-1.gcp");
    add ("utf8", gc::String::fromUTF8 ("caf\xc3\xa9 \xe2\x82\xac \xe6\x97\xa5\xe6\x9c\xac"));
    std::string longText;
    for (int i = 0; i < 300; ++i)
        longText += static_cast<char> ('a' + (i % 26));
    add ("long-300", gc::String::fromUTF8 (longText.data(), (int) longText.size()));
    add ("controls", gc::String ("a\tb\nc\rd"));
    add ("mixed", "Track 1 / pad 2");
    add ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
         "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    writeText (out / "text" / "hashing.tsv", text);
}

void capturePaths (const fs::path& out)
{
    std::string text;
    const auto add = [&text] (const std::string& key, const gc::String& value)
    {
        text += key;
        text += '\t';
        text += escapeForTsv (utf8 (value));
        text += '\n';
    };
    const auto addFile = [&add] (const std::string& key, const juce::File& file)
    {
        add (key, gc::toolkitFullPath (file));
    };

    // Construction / getFullPathName.
    addFile ("full:root-drive", gc::toolkitFile ("C:\\"));
    addFile ("full:plain-drive", gc::toolkitFile ("C:\\Users\\steve\\Documents\\Grid Controller"));
    addFile ("full:forward-slashes", gc::toolkitFile ("C:/Users/steve/Documents/Grid Controller"));
    addFile ("full:mixed-separators", gc::toolkitFile ("C:\\Users/steve\\\\Documents///Grid Controller"));
    addFile ("full:dot-and-dotdot", gc::toolkitFile ("C:\\Users\\..\\steve\\\\.\\Documents\\.\\Grid Controller"));
    addFile ("full:trailing-separator", gc::toolkitFile ("C:\\foo\\bar\\"));
    addFile ("full:trailing-forward", gc::toolkitFile ("C:/foo/bar/"));
    addFile ("full:unc-root", gc::toolkitFile ("\\\\server\\share"));
    addFile ("full:unc-folder", gc::toolkitFile ("\\\\server\\share\\folder\\x"));
    addFile ("full:unc-trailing", gc::toolkitFile ("\\\\server\\share\\folder\\"));
    addFile ("full:unc-mixed", gc::toolkitFile ("//server/share/folder//x/../y"));
    addFile ("full:unc-dotdot-root", gc::toolkitFile ("\\\\server\\share\\..\\..\\x"));
    addFile ("full:drive-dotdot-root", gc::toolkitFile ("C:\\..\\..\\x"));
    addFile ("full:single-slash-root", gc::toolkitFile ("\\"));
    addFile ("full:currently-rooted", gc::toolkitFile ("\\foo\\bar"));
    addFile ("full:dot-only", gc::toolkitFile ("C:\\a\\b\\.\\."));
    addFile ("full:deep-dotdot", gc::toolkitFile ("C:\\a\\b\\c\\..\\..\\..\\d"));
    addFile ("full:double-backslash-mid", gc::toolkitFile ("C:\\a\\\\b\\c"));

    // getChildFile.
    addFile ("child:relative", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("sub")));
    addFile ("child:relative-multi", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("sub\\dir")));
    addFile ("child:forward", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("a/b")));
    addFile ("child:absolute", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("C:\\other\\x")));
    addFile ("child:leading-backslash", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("\\rooted")));
    addFile ("child:empty", gc::toolkitFile ("C:\\Users\\steve").getChildFile (gc::toolkitText ("")));
    addFile ("child:root-base", gc::toolkitFile ("C:\\").getChildFile (gc::toolkitText ("foo")));
    addFile ("child:unc-base", gc::toolkitFile ("\\\\server\\share").getChildFile (gc::toolkitText ("sub")));
    addFile ("child:unc-folder", gc::toolkitFile ("\\\\server\\share\\folder").getChildFile (gc::toolkitText ("..\\x")));
    addFile ("child:dot", gc::toolkitFile ("C:\\a\\b").getChildFile (gc::toolkitText (".")));
    addFile ("child:dotdot", gc::toolkitFile ("C:\\a\\b").getChildFile (gc::toolkitText ("..\\c")));
    addFile ("child:trailing", gc::toolkitFile ("C:\\a\\b\\").getChildFile (gc::toolkitText ("c\\")));

    // getSiblingFile.
    addFile ("sibling:same-dir", gc::toolkitFile ("C:\\a\\b\\c.txt").getSiblingFile ("d.txt"));
    addFile ("sibling:absolute", gc::toolkitFile ("C:\\a\\b\\c.txt").getSiblingFile ("C:\\z.txt"));
    addFile ("sibling:empty", gc::toolkitFile ("C:\\a\\b\\c.txt").getSiblingFile (""));
    addFile ("sibling:relative", gc::toolkitFile ("C:\\a\\c.txt").getSiblingFile ("d/e"));

    // getParentDirectory.
    addFile ("parent:file", gc::toolkitFile ("C:\\a\\b\\c.txt").getParentDirectory());
    addFile ("parent:folder", gc::toolkitFile ("C:\\a\\b").getParentDirectory());
    addFile ("parent:child-of-root", gc::toolkitFile ("C:\\a").getParentDirectory());
    addFile ("parent:root", gc::toolkitFile ("C:\\").getParentDirectory());
    addFile ("parent:unc-file", gc::toolkitFile ("\\\\server\\share\\folder\\x").getParentDirectory());
    addFile ("parent:unc-folder", gc::toolkitFile ("\\\\server\\share\\folder").getParentDirectory());
    addFile ("parent:unc-root", gc::toolkitFile ("\\\\server\\share").getParentDirectory());
    addFile ("parent:trailing", gc::toolkitFile ("C:\\a\\b\\").getParentDirectory());

    // getFileName / getFileNameWithoutExtension.
    add ("name:file", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\c.txt").getFileName()));
    add ("name:folder", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\").getFileName()));
    add ("name:root", gc::fromToolkitText (gc::toolkitFile ("C:\\").getFileName()));
    add ("name:unc", gc::fromToolkitText (gc::toolkitFile ("\\\\server\\share\\folder\\x").getFileName()));
    add ("name:unc-root", gc::fromToolkitText (gc::toolkitFile ("\\\\server\\share").getFileName()));
    add ("stem:simple", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\c.txt").getFileNameWithoutExtension()));
    add ("stem:multi-dot", gc::fromToolkitText (gc::toolkitFile ("c.tar.gz").getFileNameWithoutExtension()));
    add ("stem:no-extension", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\noext").getFileNameWithoutExtension()));
    add ("stem:leading-dot", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\.hidden").getFileNameWithoutExtension()));
    add ("stem:trailing-dot", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\c.").getFileNameWithoutExtension()));
    add ("stem:dir-dot", gc::fromToolkitText (gc::toolkitFile ("C:\\a.b\\c").getFileNameWithoutExtension()));
    add ("name:separators-in-name", gc::fromToolkitText (gc::toolkitFile ("C:\\a\\b\\c.txt").getFileName()));

    writeText (out / "text" / "paths.tsv", text);
}

//==============================================================================
// 2. JSON (D40-b set 2)
//==============================================================================

juce::var makeJsonTree()
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("intPositive", static_cast<std::int64_t> (42));
    root->setProperty ("intNegative", static_cast<std::int64_t> (-7));
    root->setProperty ("intZero", static_cast<std::int64_t> (0));
    root->setProperty ("int64Large", static_cast<std::int64_t> (9007199254740993LL));
    root->setProperty ("boolTrue", true);
    root->setProperty ("boolFalse", false);
    root->setProperty ("emptyString", gc::toolkitText (gc::String()));
    root->setProperty ("plain", "hello world");
    root->setProperty ("quoted", "say \"hi\"");
    root->setProperty ("backslash", "a\\b");
    root->setProperty ("newline", "line1\nline2");
    root->setProperty ("crlf", "line1\r\nline2");
    root->setProperty ("tab", "a\tb");
    root->setProperty ("controlChars", gc::toolkitText (gc::String ("\x01\x08\x0c\x1f")));
    root->setProperty ("del", gc::toolkitText (gc::String ("a\x7f" "b")));
    root->setProperty ("slash", "a/b");
    root->setProperty ("nonAscii",
                       gc::toolkitText (gc::String::fromUTF8 ("caf\xc3\xa9 \xe2\x82\xac \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e \xf0\x9f\x8e\xb9")));

    juce::Array<juce::var> mixed;
    mixed.add (static_cast<std::int64_t> (1));
    mixed.add (static_cast<std::int64_t> (-2));
    mixed.add ("three");
    mixed.add (true);
    root->setProperty ("mixedArray", mixed);

    juce::Array<juce::var> emptyArray;
    root->setProperty ("emptyArray", emptyArray);

    auto* nested = new juce::DynamicObject();
    nested->setProperty ("innerInt", static_cast<std::int64_t> (7));
    nested->setProperty ("innerString", "x");
    root->setProperty ("nestedObject", juce::var (nested));

    juce::Array<juce::var> objects;
    auto* first = new juce::DynamicObject();
    first->setProperty ("id", static_cast<std::int64_t> (1));
    first->setProperty ("name", "one");
    auto* second = new juce::DynamicObject();
    second->setProperty ("id", static_cast<std::int64_t> (2));
    second->setProperty ("name", "two");
    objects.add (juce::var (first));
    objects.add (juce::var (second));
    root->setProperty ("arrayOfObjects", objects);

    auto* emptyObject = new juce::DynamicObject();
    root->setProperty ("emptyObject", juce::var (emptyObject));

    juce::Array<juce::var> nestedArrays;
    juce::Array<juce::var> innerA;
    innerA.add (static_cast<std::int64_t> (1));
    innerA.add (static_cast<std::int64_t> (2));
    juce::Array<juce::var> innerB;
    innerB.add ("x");
    nestedArrays.add (innerA);
    nestedArrays.add (innerB);
    root->setProperty ("nestedArrays", nestedArrays);

    return juce::var (root);
}

void captureJson (const fs::path& out)
{
    const juce::var tree = makeJsonTree();
    writeText (out / "json" / "vars-one-line.json",
               utf8 (juce::JSON::toString (tree, true)) + "\n");
    writeText (out / "json" / "vars-indented.json",
               utf8 (juce::JSON::toString (tree, false)) + "\n");

    // Scalar / top-level shapes.
    std::string scalars;
    const auto addScalar = [&scalars] (const std::string& key, const gc::String& value)
    {
        scalars += key + "\t" + escapeForTsv (value.toStdString()) + "\n";
    };
    addScalar ("toString(var(), true)", gc::fromToolkitText (juce::JSON::toString (juce::var(), true)));
    addScalar ("toString(var(), false)", gc::fromToolkitText (juce::JSON::toString (juce::var(), false)));

    juce::Array<juce::var> arrayRoot;
    arrayRoot.add (static_cast<std::int64_t> (1));
    arrayRoot.add ("a");
    arrayRoot.add (false);
    addScalar ("toString(arrayRoot, true)", gc::fromToolkitText (juce::JSON::toString (juce::var (arrayRoot), true)));
    addScalar ("toString(arrayRoot, false)", gc::fromToolkitText (juce::JSON::toString (juce::var (arrayRoot), false)));
    addScalar ("toString(int, true)", gc::fromToolkitText (juce::JSON::toString (juce::var (static_cast<std::int64_t> (42)), true)));
    addScalar ("toString(string, true)", gc::fromToolkitText (juce::JSON::toString (juce::var ("x"), true)));
    addScalar ("toString(bool, true)", gc::fromToolkitText (juce::JSON::toString (juce::var (true), true)));
    writeText (out / "json" / "scalars.tsv", scalars);

    // The container of a fixture project with undo history (AD-9 v12).
    gc::core::project::ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto push = [&stack] (std::unique_ptr<gc::core::undo::UndoCommand> command)
    {
        const auto status = stack.push (std::move (command));
        if (! status.ok)
            throw std::runtime_error ("container fixture: command refused: " + status.reason.toStdString());
    };

    push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000));
    push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (gc::core::kDefaultCaptureVelocity,
                                                                   gc::core::kCaptureTierHardVelocity));
    push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (gc::core::kDefaultPatternLength, 32));
    push (std::make_unique<gc::core::undo::SetSwingCommand> (gc::core::kDefaultSwingPercent, 58));
    push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (100, 75));

    const gc::String pushesText = gc::core::project::Container::serialise (doc, &stack);
    writeText (out / "json" / "container-pushes.json", utf8 (pushesText) + "\n");
    writeText (out / "json" / "container-pushes-indented.json",
               utf8 (juce::JSON::toString (juce::JSON::parse (gc::toolkitText (pushesText)), false)) + "\n");

    // One undo (the redo side is populated too).
    if (! stack.undo().ok)
        throw std::runtime_error ("container fixture: undo failed");
    writeText (out / "json" / "container-after-undo.json",
               utf8 (gc::core::project::Container::serialise (doc, &stack)) + "\n");
}

//==============================================================================
// 3. SHA-256 (D40-b set 3)
//==============================================================================

void captureSha256 (const fs::path& out)
{
    std::string text = "name\tbytes\tsha256\n";

    const auto add = [&text] (const std::string& name, const std::vector<std::uint8_t>& data)
    {
        text += name;
        text += '\t';
        text += std::to_string (data.size());
        text += '\t';
        text += utf8 (gc::fromToolkitText (juce::SHA256 (data.data(), data.size()).toHexString()));
        text += '\n';
    };

    add ("empty", {});
    add ("abc", { 'a', 'b', 'c' });
    add ("quick-brown-fox",
         std::vector<std::uint8_t> ([] (const char* s)
         {
             std::vector<std::uint8_t> v;
             for (std::size_t i = 0; s[i] != '\0'; ++i)
                 v.push_back (static_cast<std::uint8_t> (s[i]));
             return v;
         } ("The quick brown fox jumps over the lazy dog")));

    {
        std::string s = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        add ("nist-two-block", std::vector<std::uint8_t> (s.begin(), s.end()));
    }
    add ("nist-million-a", std::vector<std::uint8_t> (1000000, static_cast<std::uint8_t> ('a')));

    for (const int length : { 55, 56, 63, 64, 65, 119, 120, 127, 128, 129 })
    {
        std::vector<std::uint8_t> data ((std::size_t) length);
        for (int i = 0; i < length; ++i)
            data[(std::size_t) i] = static_cast<std::uint8_t> (i & 0xff);
        add ("length-" + std::to_string (length), data);
    }

    {
        std::vector<std::uint8_t> data (100000);
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<std::uint8_t> ((i * 31u + 7u) & 0xffu);
        add ("pattern-100000", data);
    }
    add ("zeros-32", std::vector<std::uint8_t> (32, 0));
    add ("ones-100", std::vector<std::uint8_t> (100, 0xff));

    writeText (out / "sha256" / "digests.tsv", text);
}

//==============================================================================
// 4. Zip (D40-b set 4)
//==============================================================================

std::vector<std::uint8_t> makeArchive()
{
    std::string stored;
    for (int i = 0; i < 120; ++i)
        stored += "row " + std::to_string (i) + ": the quick brown fox jumps over the lazy dog\n";
    std::string deflated;
    for (int i = 0; i < 240; ++i)
        deflated += "row " + std::to_string (i) + ": " + std::string ((std::size_t) (i % 17 + 1), 'a')
                    + " and a repeated tail that deflate will compress well\n";

    const auto fixedTime = gc::ToolkitTime (315532800000LL);   // 1980-01-01T00:00:00Z, DOS-epoch safe

    juce::ZipFile::Builder builder;
    builder.addEntry (std::make_unique<juce::MemoryInputStream> (stored.data(), stored.size(), false),
                      0, "stored/note.txt", fixedTime);
    builder.addEntry (std::make_unique<juce::MemoryInputStream> (deflated.data(), deflated.size(), false),
                      6, "deflated/note.txt", fixedTime);

    juce::MemoryOutputStream stream;
    if (! builder.writeToStream (stream, nullptr))
        throw std::runtime_error ("zip capture: writeToStream failed");

    const auto* data = static_cast<const std::uint8_t*> (stream.getData());
    return std::vector<std::uint8_t> (data, data + stream.getDataSize());
}

void captureZip (const fs::path& out)
{
    const auto archive = makeArchive();
    writeBytes (out / "zip" / "archive.zip", archive.data(), archive.size());

    juce::ZipFile zip (std::make_unique<juce::MemoryInputStream> (archive.data(), archive.size(), false));

    std::string text = "# entries\t" + std::to_string (zip.getNumEntries()) + "\n";
    text += "index\tfilename\tuncompressedSize\tisSymbolicLink\texternalFileAttributes\tfileTimeMs\tcontentBytes\tsha256\n";

    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr)
            throw std::runtime_error ("zip capture: null entry");

        std::vector<std::uint8_t> content;
        {
            std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (i));
            if (stream != nullptr)
            {
                std::uint8_t buffer[4096];
                for (;;)
                {
                    const int read = stream->read (buffer, (int) sizeof buffer);
                    if (read <= 0)
                        break;
                    content.insert (content.end(), buffer, buffer + read);
                }
            }
        }

        text += std::to_string (i);
        text += '\t';
        text += escapeForTsv (utf8 (entry->filename));
        text += '\t';
        text += std::to_string (entry->uncompressedSize);
        text += '\t';
        text += entry->isSymbolicLink ? "1" : "0";
        text += '\t';
        text += std::to_string (entry->externalFileAttributes);
        text += '\t';
        text += std::to_string (entry->fileTime.toMilliseconds());
        text += '\t';
        text += std::to_string (content.size());
        text += '\t';
        text += utf8 (gc::fromToolkitText (juce::SHA256 (content.data(), content.size()).toHexString()));
        text += '\n';
    }

    text += "lookup\tdirect-name\t" + std::string (zip.getEntry ("deflated/note.txt") != nullptr ? "found" : "missing") + "\n";

    writeText (out / "zip" / "readback.tsv", text);
}

//==============================================================================
// 5. XML (D40-b set 5): the kit-pack program fixtures of PackImporterTests
//==============================================================================

void dumpXmlElement (const juce::XmlElement& element, const int depth, std::string& text)
{
    const std::string indent ((std::size_t) depth * 2, ' ');

    if (element.isTextElement())
    {
        text += indent + "#text \"" + escapeForTsv (utf8 (element.getText())) + "\"\n";
        return;
    }

    text += indent + "<" + utf8 (element.getTagName()) + ">";
    for (int i = 0; i < element.getNumAttributes(); ++i)
        text += " " + utf8 (element.getAttributeName (i)) + "=\"" + escapeForTsv (utf8 (element.getAttributeValue (i))) + "\"";
    text += " allSubText=\"" + escapeForTsv (utf8 (element.getAllSubText())) + "\"\n";

    for (const auto* child : element.getChildIterator())
        if (child != nullptr)
            dumpXmlElement (*child, depth + 1, text);
}

void captureXml (const fs::path& out)
{
    struct XmlFixture
    {
        std::string name;
        std::string text;
    };

    const std::vector<XmlFixture> fixtures {
        { "alpha-kit.xpm",
          "<?xml version=\"1.0\"?>\n"
          "<MPCVObject>\n  <Program type=\"Drum\">\n    <ProgramName>Alpha Kit</ProgramName>\n"
          "    <Instrument number=\"1\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
          "      <Layers>\n"
          "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
          "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Kick One</SampleName></Layer>\n"
          "        <Layer number=\"2\"><Active>True</Active><Volume>0.800000</Volume><Pan>0.400000</Pan>"
          "<TuneCoarse>2</TuneCoarse><TuneFine>12</TuneFine><VelStart>64</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Snare One</SampleName></Layer>\n"
          "      </Layers>\n"
          "    </Instrument>\n"
          "    <Instrument number=\"2\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>"
          "<SimultTarget1>5</SimultTarget1>\n"
          "      <Layers>\n"
          "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
          "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Snare One</SampleName></Layer>\n"
          "      </Layers>\n"
          "    </Instrument>\n"
          "    <Instrument number=\"3\">\n      <MuteGroup>9</MuteGroup><Polyphony>1</Polyphony>\n"
          "      <Layers>\n"
          "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
          "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Kick One</SampleName></Layer>\n"
          "      </Layers>\n"
          "    </Instrument>\n"
          "  </Program>\n</MPCVObject>" },
        { "beta-kit.xpm",
          "<?xml version=\"1.0\"?>\n"
          "<MPCVObject>\n  <Program type=\"Drum\">\n"
          "    <ProgramName>Beta Kit With A Deliberately Overlong Program Name</ProgramName>\n"
          "    <Instrument number=\"17\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
          "      <Layers>\n"
          "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
          "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Tom One</SampleName></Layer>\n"
          "      </Layers>\n"
          "    </Instrument>\n"
          "  </Program>\n</MPCVObject>" },
        { "nested-kit.xpm",
          "<?xml version=\"1.0\"?>\n"
          "<MPCVObject><Program type=\"Drum\">"
          "<ProgramName>Nested Kit</ProgramName>"
          "<Instruments>"
          "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>"
          "<Layers>"
          "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
          "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
          "<SampleName>Kick</SampleName></Layer>"
          "</Layers></Instrument>"
          "</Instruments>"
          "</Program></MPCVObject>" },
        { "entities-and-comments.xpm",
          "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          "<!-- a comment before the root -->\n"
          "<MPCVObject>\n"
          "  <Program type=\"Drum\" name=\"A &amp; B &lt;c&gt; &quot;d&quot; &apos;e&apos;\">\n"
          "    <ProgramName>Entities &#65;&#x42;C</ProgramName>\n"
          "    <!-- a comment inside -->\n"
          "    <Instrument number=\"1\">\n"
          "      <SampleName><![CDATA[Raw <text> & stuff]]></SampleName>\n"
          "    </Instrument>\n"
          "  </Program>\n"
          "</MPCVObject>" },
        { "malformed.xpm",
          "<MPCVObject><Program type=\"Drum\"><ProgramName>Broken</ProgramName>" },
    };

    std::string report;
    for (const auto& fixture : fixtures)
    {
        writeText (out / "xml" / fixture.name, fixture.text);

        report += "== " + fixture.name + " ==\n";
        const auto parsed = juce::XmlDocument::parse (gc::toolkitText (gc::String::fromUTF8 (fixture.text.data(),
                                                                             (int) fixture.text.size())));
        if (parsed == nullptr)
        {
            report += "parse: failed\n\n";
            continue;
        }

        report += "parse: ok\n";
        report += "tag: " + utf8 (parsed->getTagName()) + "\n";
        report += "rootAttributes: " + std::to_string (parsed->getNumAttributes()) + "\n";
        report += "rootChildren: " + std::to_string (parsed->getNumChildElements()) + "\n";
        report += "tree:\n";
        dumpXmlElement (*parsed, 0, report);
        report += "toString: " + escapeForTsv (utf8 (parsed->toString())) + "\n\n";
    }

    writeText (out / "xml" / "parsed.txt", report);
}

//==============================================================================
// 6/7. Audio: decode + resample (D40-b sets 6 and 7)
//==============================================================================

void pushU16 (std::vector<std::uint8_t>& out, const std::uint16_t value)
{
    out.push_back (static_cast<std::uint8_t> (value & 0xff));
    out.push_back (static_cast<std::uint8_t> (value >> 8));
}

void pushU32 (std::vector<std::uint8_t>& out, const std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back (static_cast<std::uint8_t> ((value >> shift) & 0xff));
}

void pushU16Be (std::vector<std::uint8_t>& out, const std::uint16_t value)
{
    out.push_back (static_cast<std::uint8_t> (value >> 8));
    out.push_back (static_cast<std::uint8_t> (value & 0xff));
}

void pushU32Be (std::vector<std::uint8_t>& out, const std::uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back (static_cast<std::uint8_t> ((value >> shift) & 0xff));
}

void pushAscii (std::vector<std::uint8_t>& out, const char* text)
{
    for (std::size_t i = 0; text[i] != '\0'; ++i)
        out.push_back (static_cast<std::uint8_t> (text[i]));
}

void pushExtended80 (std::vector<std::uint8_t>& out, const double value)
{
    if (value <= 0.0)
    {
        for (int i = 0; i < 10; ++i)
            out.push_back (0);
        return;
    }
    int exponent = 0;
    double mantissa = value;
    while (mantissa >= 2.0) { mantissa *= 0.5; ++exponent; }
    while (mantissa < 1.0) { mantissa *= 2.0; --exponent; }

    const auto biased = static_cast<std::uint16_t> (16383 + exponent);
    const auto fraction = static_cast<std::uint64_t> (mantissa * 9223372036854775808.0);
    pushU16Be (out, biased);
    for (const int shift : { 56, 48, 40, 32, 24, 16, 8, 0 })
        out.push_back (static_cast<std::uint8_t> ((fraction >> shift) & 0xff));
}

double signalAt (const int channel, const int frame)
{
    // Deterministic, bounded and non-periodic-enough that any decode or
    // resample slip shows in the PCM.
    const double phase = 0.173 * (double) frame + 0.37 * (double) channel
                         + 0.11 * (double) ((frame * frame) % 17);
    return 0.8 * std::sin (phase) + 0.1 * std::cos (0.031 * (double) (frame * channel + 1));
}

std::vector<std::uint8_t> makeWavBytes (const int channels, const int rate, const int frames,
                                        const int bits, const int formatTag, const bool extensible)
{
    const bool isFloat = formatTag == 3;
    const int bytesPerSample = (bits + 7) / 8;
    const auto blockAlign = static_cast<std::uint16_t> (channels * bytesPerSample);
    const auto dataBytes = static_cast<std::uint32_t> (blockAlign) * static_cast<std::uint32_t> (frames);

    std::vector<std::uint8_t> fmt;
    pushU16 (fmt, static_cast<std::uint16_t> (extensible ? 0xFFFE : formatTag));
    pushU16 (fmt, static_cast<std::uint16_t> (channels));
    pushU32 (fmt, static_cast<std::uint32_t> (rate));
    pushU32 (fmt, static_cast<std::uint32_t> (rate * (int) blockAlign));
    pushU16 (fmt, blockAlign);
    pushU16 (fmt, static_cast<std::uint16_t> (bits));
    if (extensible)
    {
        pushU16 (fmt, 22);                                            // cbSize
        pushU16 (fmt, static_cast<std::uint16_t> (bits));             // wValidBitsPerSample
        pushU32 (fmt, channels == 2 ? 3u : 4u);                       // dwChannelMask
        const std::uint8_t pcmGuid[16] { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                         0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
        const std::uint8_t floatGuid[16] { 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                           0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
        const auto* guid = isFloat ? floatGuid : pcmGuid;
        fmt.insert (fmt.end(), guid, guid + 16);
    }

    std::vector<std::uint8_t> out;
    pushAscii (out, "RIFF");
    pushU32 (out, (std::uint32_t) (4 + (8 + fmt.size()) + (8 + dataBytes)));
    pushAscii (out, "WAVE");
    pushAscii (out, "fmt ");
    pushU32 (out, (std::uint32_t) fmt.size());
    out.insert (out.end(), fmt.begin(), fmt.end());
    pushAscii (out, "data");
    pushU32 (out, dataBytes);

    for (int i = 0; i < frames; ++i)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            const double s = signalAt (ch, i);
            if (isFloat && bits == 32)
            {
                const float f = static_cast<float> (s);
                std::uint32_t u = 0;
                std::memcpy (&u, &f, 4);
                pushU32 (out, u);
            }
            else if (isFloat && bits == 64)
            {
                std::uint64_t u = 0;
                std::memcpy (&u, &s, 8);
                for (int shift = 0; shift < 64; shift += 8)
                    out.push_back (static_cast<std::uint8_t> ((u >> shift) & 0xff));
            }
            else if (bits == 16)
            {
                const auto v = static_cast<std::int16_t> (std::lround (s * 32767.0));
                pushU16 (out, static_cast<std::uint16_t> (v));
            }
            else if (bits == 24)
            {
                const auto v = static_cast<std::int32_t> (std::lround (s * 8388607.0));
                const auto u = static_cast<std::uint32_t> (v);
                out.push_back (static_cast<std::uint8_t> (u & 0xff));
                out.push_back (static_cast<std::uint8_t> ((u >> 8) & 0xff));
                out.push_back (static_cast<std::uint8_t> ((u >> 16) & 0xff));
            }
            else if (bits == 32)
            {
                const auto v = static_cast<std::int32_t> (std::lround (s * 2147483647.0));
                pushU32 (out, static_cast<std::uint32_t> (v));
            }
            else
            {
                throw std::runtime_error ("unsupported wav bit depth");
            }
        }
    }
    return out;
}

std::vector<std::uint8_t> makeAiffBytes (const int channels, const int rate, const int frames)
{
    const auto dataBytes = static_cast<std::uint32_t> (frames * channels * 2);

    std::vector<std::uint8_t> out;
    pushAscii (out, "FORM");
    pushU32Be (out, 4u + (8u + 18u) + (8u + 8u + dataBytes));
    pushAscii (out, "AIFF");

    pushAscii (out, "COMM");
    pushU32Be (out, 18u);
    pushU16Be (out, static_cast<std::uint16_t> (channels));
    pushU32Be (out, static_cast<std::uint32_t> (frames));
    pushU16Be (out, 16u);
    pushExtended80 (out, static_cast<double> (rate));

    pushAscii (out, "SSND");
    pushU32Be (out, 8u + dataBytes);
    pushU32Be (out, 0u);
    pushU32Be (out, 0u);

    for (int i = 0; i < frames; ++i)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto v = static_cast<std::int16_t> (std::lround (signalAt (ch, i) * 32767.0));
            pushU16Be (out, static_cast<std::uint16_t> (v));
        }
    }
    return out;
}

std::vector<std::uint8_t> makeMp3Bytes (const int frames)
{
    // One minimal MPEG-1 Layer III frame, mono, 44.1 kHz, 128 kbps: 0xFF 0xFB
    // sync, bitrate index 9, sampling index 0, no padding, mono mode (0xC0).
    // Frame length = floor (144 * 128000 / 44100) = 417 bytes; silent granules.
    std::vector<std::uint8_t> bytes;
    for (int f = 0; f < frames; ++f)
    {
        bytes.push_back (0xFF);
        bytes.push_back (0xFB);
        bytes.push_back (0x90);
        bytes.push_back (0xC0);
        bytes.insert (bytes.end(), (std::size_t) 417 - 4, (std::uint8_t) 0);
    }
    return bytes;
}

std::vector<std::uint8_t> interleavedFloatBytes (const std::vector<float>& planar,
                                                 const int channels, const std::int64_t frames)
{
    std::vector<std::uint8_t> out;
    out.reserve ((std::size_t) frames * (std::size_t) channels * 4);
    for (std::int64_t i = 0; i < frames; ++i)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            const float v = planar[(std::size_t) ch * (std::size_t) frames + (std::size_t) i];
            std::uint32_t u = 0;
            std::memcpy (&u, &v, 4);
            pushU32 (out, u);
        }
    }
    return out;
}

void captureAudio (const fs::path& out)
{
    struct AudioFixture
    {
        std::string name;
        std::vector<std::uint8_t> bytes;
    };

    std::vector<AudioFixture> fixtures;
    fixtures.push_back ({ "wav-16-mono-44100", makeWavBytes (1, 44100, 96, 16, 1, false) });
    fixtures.push_back ({ "wav-16-stereo-48000", makeWavBytes (2, 48000, 96, 16, 1, false) });
    fixtures.push_back ({ "wav-24-mono-44100", makeWavBytes (1, 44100, 96, 24, 1, false) });
    fixtures.push_back ({ "wav-24-stereo-48000", makeWavBytes (2, 48000, 96, 24, 1, false) });
    fixtures.push_back ({ "wav-32int-mono-48000", makeWavBytes (1, 48000, 96, 32, 1, false) });
    fixtures.push_back ({ "wav-32float-mono-44100", makeWavBytes (1, 44100, 96, 32, 3, false) });
    fixtures.push_back ({ "wav-64float-mono-48000", makeWavBytes (1, 48000, 96, 64, 3, false) });
    fixtures.push_back ({ "wav-extensible-24-stereo-48000", makeWavBytes (2, 48000, 96, 24, 1, true) });
    fixtures.push_back ({ "aiff-16-mono-44100", makeAiffBytes (1, 44100, 96) });
    fixtures.push_back ({ "aiff-16-stereo-48000", makeAiffBytes (2, 48000, 96) });
    fixtures.push_back ({ "mp3-2frames-mono-44100", makeMp3Bytes (2) });

    std::string manifest = "name\tformat\tchannels\tsampleRate\tbits\tsamples\tdecodedSha256\tresampledRate\tsamplesResampled\tresampledSha256\trefusal\n";

    for (const auto& fixture : fixtures)
    {
        writeBytes (out / "audio" / (fixture.name + ".bin"), fixture.bytes.data(), fixture.bytes.size());

        // openGuardedReader's byte view is the project's char vector.
        const std::vector<char> charBytes (fixture.bytes.begin(), fixture.bytes.end());

        gc::core::project::GuardedReader guarded;
        gc::String reason;
        if (! gc::core::project::openGuardedReader (charBytes, 10'000'000, guarded, reason).ok)
        {
            // A refusal is behaviour too: record it verbatim (the guarded decode
            // rejects the 64-bit float WAV - the toolkit's WAV reader supports
            // 8/16/24/32-bit only), with no decoded PCM to compare.
            manifest += fixture.name + "\trefused\t\t\t\t\t\t\t\t\t" + escapeForTsv (reason.toStdString()) + "\n";
            continue;
        }

        const int channels = guarded.channels;
        const std::int64_t length = guarded.lengthSamples;
        const double srcRate = guarded.sampleRate;

        std::vector<float> planar ((std::size_t) channels * (std::size_t) length, 0.0f);
        std::int64_t done = 0;
        while (done < length)
        {
            const int chunk = (int) std::min<std::int64_t> (4096, length - done);
            std::vector<float*> pointers ((std::size_t) channels);
            for (int ch = 0; ch < channels; ++ch)
                pointers[(std::size_t) ch] = planar.data() + (std::size_t) ch * (std::size_t) length + (std::size_t) done;
            if (! guarded.reader->read (pointers.data(), channels, done, chunk))
                throw std::runtime_error ("decode read failed " + fixture.name);
            done += chunk;
        }

        const std::vector<std::uint8_t> decoded = interleavedFloatBytes (planar, channels, length);
        writeBytes (out / "audio" / (fixture.name + ".decoded.f32"), decoded.data(), decoded.size());

        // The sample-rate conversion exactly as the pool's single-buffer path
        // does it (Catmull-Rom, one interpolator per channel, floored length).
        const int projectRate = srcRate == 44100.0 ? 48000 : 44100;
        const std::int64_t outLen = length * (std::int64_t) projectRate / (std::int64_t) srcRate;
        const double speedRatio = srcRate / (double) projectRate;

        std::vector<float> outPlanar ((std::size_t) channels * (std::size_t) outLen, 0.0f);
        for (int ch = 0; ch < channels; ++ch)
        {
            juce::Interpolators::CatmullRom interpolator;
            interpolator.process (speedRatio,
                                  planar.data() + (std::size_t) ch * (std::size_t) length,
                                  outPlanar.data() + (std::size_t) ch * (std::size_t) outLen,
                                  (int) outLen);
        }

        const std::vector<std::uint8_t> resampled = interleavedFloatBytes (outPlanar, channels, outLen);
        writeBytes (out / "audio" / (fixture.name + ".resampled.f32"), resampled.data(), resampled.size());

        manifest += fixture.name;
        manifest += '\t';
        manifest += guarded.formatName != nullptr ? guarded.formatName : "";
        manifest += '\t';
        manifest += std::to_string (channels);
        manifest += '\t';
        manifest += std::to_string ((std::int64_t) srcRate);
        manifest += '\t';
        manifest += std::to_string (guarded.reader->bitsPerSample);
        manifest += '\t';
        manifest += std::to_string (length);
        manifest += '\t';
        manifest += utf8 (gc::fromToolkitText (juce::SHA256 (decoded.data(), decoded.size()).toHexString()));
        manifest += '\t';
        manifest += std::to_string (projectRate);
        manifest += '\t';
        manifest += std::to_string (outLen);
        manifest += '\t';
        manifest += utf8 (gc::fromToolkitText (juce::SHA256 (resampled.data(), resampled.size()).toHexString()));
        manifest += "\t\n";
    }

    writeText (out / "audio" / "manifest.tsv", manifest);
}

} // namespace

int main (int argc, char** argv)
{
    if (argc != 2)
    {
        std::fprintf (stderr, "usage: gc_capture_epic3 <output-dir>\n");
        return 2;
    }

    try
    {
        const fs::path output = fs::path (argv[1]);
        fs::create_directories (output);
        captureTextFormatting (output);
        captureHashing (output);
        capturePaths (output);
        captureJson (output);
        captureSha256 (output);
        captureZip (output);
        captureXml (output);
        captureAudio (output);
    }
    catch (const std::exception& e)
    {
        std::fprintf (stderr, "capture failed: %s\n", e.what());
        return 1;
    }

    std::printf ("epic3 fixtures captured\n");
    return 0;
}
