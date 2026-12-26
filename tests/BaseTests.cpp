// Story 42 (Epic 3): tests for core/base - the story-40 text/hash/path vectors
// and the unit surface of gc::String, Array, StringArray, Path, Time,
// AudioBuffer and Math.

#include <doctest/doctest.h>

#include "base/Array.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"
#include "base/Path.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Time.h"
#include "Constants.h"
#include "base/Variant.h"
#include "base/Json.h"
#include "project/Container.h"
#include "project/ProjectDoc.h"
#include "project/Xml.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if ! defined (_WIN32)
#include <unistd.h>
#endif

namespace
{
namespace fs = std::filesystem;

std::string fixturePath (const char* name)
{
    return (fs::path (GC_EPIC3_FIXTURES_DIR) / "text" / name).string();
}

std::string readWholeFile (const char* name)
{
    std::ifstream in (fixturePath (name), std::ios::binary);
    REQUIRE (in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string unescapeTsv (const std::string& text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '\\')
        {
            out.push_back (text[i]);
            continue;
        }
        if (i + 1 >= text.size())
        {
            out.push_back ('\\');
            break;
        }
        const char next = text[++i];
        switch (next)
        {
            case '\\': out.push_back ('\\'); break;
            case 'n': out.push_back ('\n'); break;
            case 'r': out.push_back ('\r'); break;
            case 't': out.push_back ('\t'); break;
            case 'x':
                if (i + 2 < text.size())
                {
                    const auto hex = text.substr (i + 1, 2);
                    out.push_back (static_cast<char> (std::stoi (hex, nullptr, 16)));
                    i += 2;
                }
                break;
            default:
                out.push_back (next);
                break;
        }
    }
    return out;
}

void splitLine (const std::string& line, std::string& first, std::string& second, bool unescapeSecond)
{
    const auto tab = line.find ('\t');
    REQUIRE (tab != std::string::npos);
    first = line.substr (0, tab);
    second = unescapeSecond ? unescapeTsv (line.substr (tab + 1)) : line.substr (tab + 1);
}

double doubleByName (const std::string& name)
{
    static const std::map<std::string, double> values {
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
    const auto it = values.find (name);
    REQUIRE (it != values.end());
    return it->second;
}

std::map<std::string, std::string> actualFormatting()
{
    std::map<std::string, std::string> actual;
    const auto add = [&actual] (std::string key, const gc::String& value)
    {
        actual.emplace (std::move (key), value.toStdString());
    };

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

    {
        const std::vector<std::pair<std::string, double>> values {
            { "0.0", 0.0 }, { "-0.0", -0.0 }, { "1.0", 1.0 }, { "-1.0", -1.0 }, { "0.5", 0.5 },
            { "-0.5", -0.5 }, { "0.1", 0.1 }, { "-0.1", -0.1 }, { "1/3", 1.0 / 3.0 },
            { "-2/3", -2.0 / 3.0 }, { "pi", 3.141592653589793 }, { "123456.789", 123456.789 },
            { "1e-9", 1e-9 }, { "1e-30", 1e-30 }, { "1e-300", 1e-300 }, { "1e20", 1e20 },
            { "1e300", 1e300 }, { "min-normal", 2.2250738585072014e-308 },
            { "max-double", 1.7976931348623157e308 }, { "0.1+0.2", 0.1 + 0.2 },
            { "0.30000000000000004", 0.30000000000000004 }, { "2^53+1", 9007199254740993.0 },
            { "1000000.0", 1000000.0 }, { "123456789012345.0", 123456789012345.0 },
            { "-1.5e-7", -1.5e-7 }, { "1.5e-7", 1.5e-7 }, { "2.5e-7", 2.5e-7 },
            { "float(0.1)", static_cast<double> (0.1f) }, { "float(1/3)", static_cast<double> (1.0f / 3.0f) },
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
         gc::String::formatted ("%lld frames @%gHz %dch - dropped %lld", 48000LL, 44100.0, 2, 0LL));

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

    return actual;
}

std::string hashInputForName (const std::string& name)
{
    if (name == "empty") return {};
    if (name == "A") return "A";
    if (name == "ab") return "ab";
    if (name == "hello") return "hello";
    if (name == "Kick One") return "Kick One";
    if (name == "Project-1.gcp") return "Project-1.gcp";
    if (name == "0") return "0";
    if (name == "123") return "123";
    if (name == "windows-path") return "C:\\Users\\steve\\AppData\\Roaming\\GridController\\projects\\Project-1.gcp";
    if (name == "posix-path") return "/data/user/0/uk.steveveitch.gridcontroller/files/projects/Project-1.gcp";
    if (name == "utf8") return "caf\xc3\xa9 \xe2\x82\xac \xe6\x97\xa5\xe6\x9c\xac";
    if (name == "long-300")
    {
        std::string s;
        for (int i = 0; i < 300; ++i)
            s += static_cast<char> ('a' + (i % 26));
        return s;
    }
    if (name == "controls") return "a\tb\nc\rd";
    if (name == "mixed") return "Track 1 / pad 2";
    if (name == "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")
        return std::string (64, 'a');
    REQUIRE (false);
    return {};
}

std::map<std::string, std::string> actualPaths()
{
    std::map<std::string, std::string> actual;
    const auto add = [&actual] (const std::string& key, const gc::String& value)
    {
        actual.emplace (key, value.toStdString());
    };
    const auto addPath = [&add] (const std::string& key, const gc::Path& path)
    {
        add (key, path.getFullPathName());
    };

    addPath ("full:root-drive", gc::Path ("C:\\"));
    addPath ("full:plain-drive", gc::Path ("C:\\Users\\steve\\Documents\\Grid Controller"));
    addPath ("full:forward-slashes", gc::Path ("C:/Users/steve/Documents/Grid Controller"));
    addPath ("full:mixed-separators", gc::Path ("C:\\Users/steve\\\\Documents///Grid Controller"));
    addPath ("full:dot-and-dotdot", gc::Path ("C:\\Users\\..\\steve\\\\.\\Documents\\.\\Grid Controller"));
    addPath ("full:trailing-separator", gc::Path ("C:\\foo\\bar\\"));
    addPath ("full:trailing-forward", gc::Path ("C:/foo/bar/"));
    addPath ("full:unc-root", gc::Path ("\\\\server\\share"));
    addPath ("full:unc-folder", gc::Path ("\\\\server\\share\\folder\\x"));
    addPath ("full:unc-trailing", gc::Path ("\\\\server\\share\\folder\\"));
    addPath ("full:unc-mixed", gc::Path ("//server/share/folder//x/../y"));
    addPath ("full:unc-dotdot-root", gc::Path ("\\\\server\\share\\..\\..\\x"));
    addPath ("full:drive-dotdot-root", gc::Path ("C:\\..\\..\\x"));
    addPath ("full:single-slash-root", gc::Path ("\\"));
    addPath ("full:currently-rooted", gc::Path ("\\foo\\bar"));
    addPath ("full:dot-only", gc::Path ("C:\\a\\b\\.\\."));
    addPath ("full:deep-dotdot", gc::Path ("C:\\a\\b\\c\\..\\..\\..\\d"));
    addPath ("full:double-backslash-mid", gc::Path ("C:\\a\\\\b\\c"));

    addPath ("child:relative", gc::Path ("C:\\Users\\steve").getChildFile ("sub"));
    addPath ("child:relative-multi", gc::Path ("C:\\Users\\steve").getChildFile ("sub\\dir"));
    addPath ("child:forward", gc::Path ("C:\\Users\\steve").getChildFile ("a/b"));
    addPath ("child:absolute", gc::Path ("C:\\Users\\steve").getChildFile ("C:\\other\\x"));
    addPath ("child:leading-backslash", gc::Path ("C:\\Users\\steve").getChildFile ("\\rooted"));
    addPath ("child:empty", gc::Path ("C:\\Users\\steve").getChildFile (""));
    addPath ("child:root-base", gc::Path ("C:\\").getChildFile ("foo"));
    addPath ("child:unc-base", gc::Path ("\\\\server\\share").getChildFile ("sub"));
    addPath ("child:unc-folder", gc::Path ("\\\\server\\share\\folder").getChildFile ("..\\x"));
    addPath ("child:dot", gc::Path ("C:\\a\\b").getChildFile ("."));
    addPath ("child:dotdot", gc::Path ("C:\\a\\b").getChildFile ("..\\c"));
    addPath ("child:trailing", gc::Path ("C:\\a\\b\\").getChildFile ("c\\"));

    addPath ("sibling:same-dir", gc::Path ("C:\\a\\b\\c.txt").getSiblingFile ("d.txt"));
    addPath ("sibling:absolute", gc::Path ("C:\\a\\b\\c.txt").getSiblingFile ("C:\\z.txt"));
    addPath ("sibling:empty", gc::Path ("C:\\a\\b\\c.txt").getSiblingFile (""));
    addPath ("sibling:relative", gc::Path ("C:\\a\\c.txt").getSiblingFile ("d/e"));

    addPath ("parent:file", gc::Path ("C:\\a\\b\\c.txt").getParentDirectory());
    addPath ("parent:folder", gc::Path ("C:\\a\\b").getParentDirectory());
    addPath ("parent:child-of-root", gc::Path ("C:\\a").getParentDirectory());
    addPath ("parent:root", gc::Path ("C:\\").getParentDirectory());
    addPath ("parent:unc-file", gc::Path ("\\\\server\\share\\folder\\x").getParentDirectory());
    addPath ("parent:unc-folder", gc::Path ("\\\\server\\share\\folder").getParentDirectory());
    addPath ("parent:unc-root", gc::Path ("\\\\server\\share").getParentDirectory());
    addPath ("parent:trailing", gc::Path ("C:\\a\\b\\").getParentDirectory());

    add ("name:file", gc::Path ("C:\\a\\b\\c.txt").getFileName());
    add ("name:folder", gc::Path ("C:\\a\\b\\").getFileName());
    add ("name:root", gc::Path ("C:\\").getFileName());
    add ("name:unc", gc::Path ("\\\\server\\share\\folder\\x").getFileName());
    add ("name:unc-root", gc::Path ("\\\\server\\share").getFileName());
    add ("stem:simple", gc::Path ("C:\\a\\b\\c.txt").getFileNameWithoutExtension());
    add ("stem:multi-dot", gc::Path ("c.tar.gz").getFileNameWithoutExtension());
    add ("stem:no-extension", gc::Path ("C:\\a\\b\\noext").getFileNameWithoutExtension());
    add ("stem:leading-dot", gc::Path ("C:\\a\\.hidden").getFileNameWithoutExtension());
    add ("stem:trailing-dot", gc::Path ("C:\\a\\b\\c.").getFileNameWithoutExtension());
    add ("stem:dir-dot", gc::Path ("C:\\a.b\\c").getFileNameWithoutExtension());
    add ("name:separators-in-name", gc::Path ("C:\\a\\b\\c.txt").getFileName());
    return actual;
}
} // namespace

//==============================================================================
// Story-40 vectors
//==============================================================================

TEST_CASE ("Base: story-40 text formatting vectors")
{
    const auto actual = actualFormatting();
    const std::string fixture = readWholeFile ("formatting.tsv");
    std::size_t rows = 0;
    std::istringstream in (fixture);
    std::string line;
    while (std::getline (in, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        std::string key;
        std::string expected;
        splitLine (line, key, expected, true);
        const auto it = actual.find (key);
        INFO ("key: " << key);
        REQUIRE (it != actual.end());
        CHECK (it->second == expected);
        ++rows;
    }
    CHECK (rows == actual.size());
}

TEST_CASE ("Base: story-40 hash vectors")
{
    const std::string fixture = readWholeFile ("hashing.tsv");
    std::istringstream in (fixture);
    std::string line;
    int rows = 0;
    while (std::getline (in, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        const auto tab1 = line.find ('\t');
        const auto tab2 = line.find ('\t', tab1 + 1);
        REQUIRE (tab1 != std::string::npos);
        REQUIRE (tab2 != std::string::npos);
        const std::string name = line.substr (0, tab1);
        const std::int64_t expected64 = std::stoll (line.substr (tab1 + 1, tab2 - tab1 - 1));
        const std::uint32_t expected32 = static_cast<std::uint32_t> (std::stoul (line.substr (tab2 + 1)));
        const gc::String input (hashInputForName (name));
        INFO ("name: " << name);
        CHECK (input.hashCode64() == expected64);
        CHECK (static_cast<std::uint32_t> (input.hashCode()) == expected32);
        ++rows;
    }
    CHECK (rows == 15);
}

TEST_CASE ("Base: story-40 Windows path vectors")
{
    if (! gc::Path::getSeparatorString().equalsIgnoreCase ("\\"))
    {
        MESSAGE ("Windows path vectors are skipped on POSIX");
        return;
    }
    const auto actual = actualPaths();
    const std::string fixture = readWholeFile ("paths.tsv");
    std::istringstream in (fixture);
    std::string line;
    std::size_t rows = 0;
    while (std::getline (in, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        std::string key;
        std::string expected;
        splitLine (line, key, expected, true);
        const auto it = actual.find (key);
        INFO ("key: " << key);
        REQUIRE (it != actual.end());
        CHECK (it->second == expected);
        ++rows;
    }
    CHECK (rows == actual.size());
}

//==============================================================================
// String: construction, queries, slicing, editing, comparison, parsing, bytes
//==============================================================================

TEST_CASE ("String: default and literal construction") { gc::String a; CHECK (a.isEmpty()); CHECK (gc::String ("abc").toStdString() == "abc"); CHECK (gc::String ("", 0).isEmpty()); }
TEST_CASE ("String: std::string and string_view construction") { CHECK (gc::String (std::string ("xy")).toStdString() == "xy"); CHECK (gc::String (std::string_view ("uvw")).toStdString() == "uvw"); }
TEST_CASE ("String: multibyte length counts code points") { const gc::String s = gc::String::fromUTF8 ("caf\xc3\xa9 \xe2\x82\xac"); CHECK (s.length() == 6); CHECK (s.getNumBytesAsUTF8() == 9); }
TEST_CASE ("String: fromUTF8 with byte length") { const char text[] = "abcdef"; CHECK (gc::String::fromUTF8 (text, 3).toStdString() == "abc"); CHECK (gc::String::fromUTF8 (text, -1).toStdString() == "abcdef"); }
TEST_CASE ("String: integral char and bool format numerically") { CHECK (gc::String ('A').toStdString() == "65"); CHECK (gc::String (true).toStdString() == "1"); CHECK (gc::String (false).toStdString() == "0"); }
TEST_CASE ("String: float constructor behaves as double") { CHECK (gc::String (1.5f).toStdString() == "1.5"); }
TEST_CASE ("String: empty and contains") { const gc::String s ("Hello World"); CHECK (s.isNotEmpty()); CHECK (s.contains ("World")); CHECK_FALSE (s.contains ("world")); CHECK (s.contains ("world", true)); CHECK (s.containsIgnoreCase ("HELLO")); }
TEST_CASE ("String: containsChar") { const gc::String s ("abc"); CHECK (s.containsChar ('b')); CHECK_FALSE (s.containsChar ('z')); }
TEST_CASE ("String: startsWith forms") { const gc::String s ("Hello"); CHECK (s.startsWith ("He")); CHECK_FALSE (s.startsWith ("he")); CHECK (s.startsWith ("he", true)); CHECK (s.startsWithIgnoreCase ("HEL")); CHECK (s.startsWithChar ('H')); CHECK_FALSE (s.startsWithChar ('h')); }
TEST_CASE ("String: endsWith forms") { const gc::String s ("Hello"); CHECK (s.endsWith ("lo")); CHECK_FALSE (s.endsWith ("LO")); CHECK (s.endsWith ("LO", true)); CHECK (s.endsWithIgnoreCase ("LLO")); CHECK (s.endsWithChar ('o')); CHECK_FALSE (s.endsWithChar ('O')); }
TEST_CASE ("String: indexOf and variants") { const gc::String s ("abcabc"); CHECK (s.indexOf ("bc") == 1); CHECK (s.indexOf ("bc", 2) == 4); CHECK (s.indexOf ("BC", 0, true) == 1); CHECK (s.indexOfIgnoreCase ("CA") == 2); CHECK (s.indexOfChar ('c') == 2); CHECK (s.indexOfChar ('c', 3) == 5); }
TEST_CASE ("String: lastIndexOf and variants") { const gc::String s ("abcabc"); CHECK (s.lastIndexOf ("bc") == 4); CHECK (s.lastIndexOf ("BC") == -1); CHECK (s.lastIndexOf ("BC", true) == 4); CHECK (s.lastIndexOfIgnoreCase ("AB") == 3); CHECK (s.lastIndexOfChar ('c') == 5); CHECK (s.lastIndexOfChar ('z') == -1); }
TEST_CASE ("String: missing search returns expected") { const gc::String s ("abc"); CHECK (s.indexOf ("z") == -1); CHECK (s.startsWith ("abcd") == false); CHECK (s.endsWith ("abcd") == false); CHECK (s.fromFirstOccurrenceOf ("z", false, false).isEmpty()); CHECK (s.fromLastOccurrenceOf ("z", false, false).isEmpty()); CHECK (s.upToFirstOccurrenceOf ("z", false, false) == "abc"); CHECK (s.upToLastOccurrenceOf ("z", false, false) == "abc"); }
TEST_CASE ("String: substring clamps") { const gc::String s ("abcdef"); CHECK (s.substring (2) == "cdef"); CHECK (s.substring (2, 4) == "cd"); CHECK (s.substring (-5, 2) == "ab"); CHECK (s.substring (4, 99) == "ef"); CHECK (s.substring (5, 2).isEmpty()); }
TEST_CASE ("String: dropLastCharacters") { CHECK (gc::String ("abcd").dropLastCharacters (2) == "ab"); CHECK (gc::String ("abcd").dropLastCharacters (0) == "abcd"); CHECK (gc::String ("abcd").dropLastCharacters (9).isEmpty()); }
TEST_CASE ("String: dropFirstCharacters and getLastCharacters") { CHECK (gc::String ("abcd").dropFirstCharacters (1) == "bcd"); CHECK (gc::String ("abcd").getLastCharacters (2) == "cd"); CHECK (gc::String ("abcd").getLastCharacters (9) == "abcd"); }
TEST_CASE ("String: occurrence slicing includes and excludes") { const gc::String s ("one/two/three"); CHECK (s.fromFirstOccurrenceOf ("/", false, false) == "two/three"); CHECK (s.fromFirstOccurrenceOf ("/", true, false) == "/two/three"); CHECK (s.fromLastOccurrenceOf ("/", false, false) == "three"); CHECK (s.fromLastOccurrenceOf ("/", true, false) == "/three"); CHECK (s.upToFirstOccurrenceOf ("/", false, false) == "one"); CHECK (s.upToFirstOccurrenceOf ("/", true, false) == "one/"); CHECK (s.upToLastOccurrenceOf ("/", false, false) == "one/two"); CHECK (s.upToLastOccurrenceOf ("/", true, false) == "one/two/"); }
TEST_CASE ("String: replace replaces every occurrence") { gc::String s ("a-b-c"); s = s.replace ("-", "+"); CHECK (s == "a+b+c"); s = s.replace ("A", "z", true); CHECK (s == "z+b+c"); const gc::String original ("a-b"); CHECK (original.replace ("-", "^") == "a^b"); CHECK (original == "a-b"); }
TEST_CASE ("String: replace empty search is a no-op") { gc::String s ("abc"); s = s.replace ("", "x"); CHECK (s == "abc"); }
TEST_CASE ("String: replaceCharacter") { const gc::String s ("a.b.c"); CHECK (s.replaceCharacter ('.', '_') == "a_b_c"); CHECK (s == "a.b.c"); }
TEST_CASE ("String: trim removes control code points") { CHECK (gc::String (" \t abc \r\n").trim() == "abc"); CHECK (gc::String ("abc \t").trimEnd() == "abc"); CHECK (gc::String ("  abc").trimEnd() == "  abc"); }
TEST_CASE ("String: ASCII only case conversion") { CHECK (gc::String ("AbC").toLowerCase() == "abc"); CHECK (gc::String ("aBc").toUpperCase() == "ABC"); const gc::String utf8 = gc::String::fromUTF8 ("caf\xc3\xa9"); CHECK (utf8.toUpperCase().toStdString() == "CAF\xc3\xa9"); }
TEST_CASE ("String: equalsIgnoreCase and compareIgnoreCase") { CHECK (gc::String ("Abc").equalsIgnoreCase ("aBC")); CHECK_FALSE (gc::String ("Abc").equalsIgnoreCase ("abd")); CHECK (gc::String ("abc").compareIgnoreCase ("ABC") == 0); CHECK (gc::String ("abc").compareIgnoreCase ("ABD") < 0); CHECK (gc::String ("ABC").compareIgnoreCase ("abd") < 0); }
TEST_CASE ("String: comparisons with literals and ordering") { const gc::String s ("abc"); CHECK (s == "abc"); CHECK ("abc" == s); CHECK (s != "abd"); CHECK ("abd" != s); CHECK (s < "abd"); CHECK ("abb" < s); std::set<gc::String> ordered; ordered.insert ("b"); ordered.insert ("a"); ordered.insert ("c"); CHECK ((*ordered.begin()) == "a"); }
TEST_CASE ("String: toInt and parse forms") { CHECK (gc::String ("42").toInt() == 42); CHECK (gc::String (" -17xyz").toInt() == -17); CHECK (gc::String ("+8").getIntValue() == 8); CHECK (gc::String ("abc").toInt() == 0); CHECK (gc::String ("0").toInt() == 0); }
TEST_CASE ("String: toInt64") { CHECK (gc::String ("9007199254740993").toInt64() == 9007199254740993LL); CHECK (gc::String ("-5").toInt64() == -5); }
TEST_CASE ("String: getDoubleValue") { CHECK (gc::String ("1.5").getDoubleValue() == doctest::Approx (1.5)); CHECK (gc::String ("2.5xyz").getDoubleValue() == doctest::Approx (2.5)); CHECK (gc::String ("nope").getDoubleValue() == 0.0); }
TEST_CASE ("String: toRawUTF8 and getNumBytesAsUTF8") { const gc::String s = gc::String::fromUTF8 ("\xc3\xa9"); CHECK (std::strcmp (s.toRawUTF8(), "\xc3\xa9") == 0); CHECK (s.getNumBytesAsUTF8() == 2); CHECK (s.toStdString() == "\xc3\xa9"); }
TEST_CASE ("String: copyToUTF8 truncates and terminates") { const gc::String s ("abcdef"); char slot[4] {}; const int written = s.copyToUTF8 (slot, 4); CHECK (written == 4); CHECK (std::strcmp (slot, "abc") == 0); char big[8] {}; CHECK (s.copyToUTF8 (big, 8) == 7); CHECK (std::strcmp (big, "abcdef") == 0); }
TEST_CASE ("String: toWideCharPointer round trip") { const gc::String s ("abc"); const wchar_t* w = s.toWideCharPointer(); REQUIRE (w != nullptr); CHECK (w[0] == L'a'); CHECK (w[1] == L'b'); CHECK (w[2] == L'c'); CHECK (w[3] == L'\0'); }
TEST_CASE ("String: code point iteration") { const gc::String s = gc::String::fromUTF8 ("a\xc3\xa9z"); std::vector<char32_t> seen; for (const char32_t c : s) seen.push_back (c); REQUIRE (seen.size() == 3); CHECK (seen[0] == U'a'); CHECK (seen[1] == 0xe9); CHECK (seen[2] == U'z'); CHECK (s[0] == U'a'); CHECK (s[1] == 0xe9); CHECK (s[2] == U'z'); }
TEST_CASE ("String: charToString encodes UTF-8") { CHECK (gc::String::charToString (U'A').toStdString() == "A"); CHECK (gc::String::charToString (0x20ac).toStdString() == "\xe2\x82\xac"); CHECK (gc::String::charToString (0x1f3b9).getNumBytesAsUTF8() == 4); }
TEST_CASE ("String: repeatedString") { CHECK (gc::String::repeatedString ("ab", 3) == "ababab"); CHECK (gc::String::repeatedString ("x", 0).isEmpty()); }
TEST_CASE ("String: append and clear") { gc::String s ("a"); s.append ("bc"); s.append ("def", 2); CHECK (s == "abcde"); s.clear(); CHECK (s.isEmpty()); }
TEST_CASE ("String: concatenation operators") { const gc::String a ("ab"); const gc::String b ("cd"); CHECK (a + b == "abcd"); CHECK (a + "x" == "abx"); CHECK ("x" + a == "xab"); CHECK (a + std::string ("y") == "aby"); CHECK (std::string ("z") + a == "zab"); gc::String c (a); c += "!"; c += '?'; CHECK (c == "ab!?"); }
TEST_CASE ("String: stream append operators") { gc::String s; s << "a" << 1 << 2.5 << 'b' << 3LL; CHECK (s == "a12.5b3"); }
TEST_CASE ("String: rvalue stream chain") { gc::String s = gc::String ("x") << "y" << 7; CHECK (s == "xy7"); }
TEST_CASE ("String: ostream operator writes utf8") { std::ostringstream out; out << gc::String::fromUTF8 ("caf\xc3\xa9"); CHECK (out.str() == "caf\xc3\xa9"); }
TEST_CASE ("String: formatted basic") { CHECK (gc::String::formatted ("%d-%s", 7, "x") == "7-x"); CHECK (gc::String::formatted ("plain") == "plain"); }

//==============================================================================
// Array
//==============================================================================

TEST_CASE ("Array: add and size") { gc::Array<int> a; a.add (1); a.add (2); CHECK (a.size() == 2); CHECK (a.length() == 2); CHECK_FALSE (a.isEmpty()); }
TEST_CASE ("Array: get forms") { gc::Array<int> a; a.add (10); CHECK (a.get (0) == 10); CHECK (a.get (5) == 0); CHECK (a.get (-1) == 0); CHECK (a.getUnchecked (0) == 10); CHECK (a.getReference (0) == 10); a[0] = 11; CHECK (a.get (0) == 11); }
TEST_CASE ("Array: removeAllInstancesOf") { gc::Array<int> a { 1, 2, 1, 3, 1 }; a.removeAllInstancesOf (1); CHECK (a.size() == 2); CHECK (a.get (0) == 2); CHECK (a.get (1) == 3); }
TEST_CASE ("Array: addIfNotAlreadyThere and contains") { gc::Array<int> a; a.addIfNotAlreadyThere (3); a.addIfNotAlreadyThere (3); a.addIfNotAlreadyThere (4); CHECK (a.size() == 2); CHECK (a.contains (4)); CHECK_FALSE (a.contains (5)); CHECK (a.indexOf (4) == 1); }
TEST_CASE ("Array: insert remove set and value copies") { gc::Array<int> a { 1, 3 }; a.insert (1, 2); CHECK (a.size() == 3); CHECK (a.get (1) == 2); a.remove (0); CHECK (a.get (0) == 2); a.set (0, 9); CHECK (a.get (0) == 9); gc::Array<int> b = a; b.add (5); CHECK (a.size() == 2); CHECK (b.size() == 3); }

//==============================================================================
// StringArray
//==============================================================================

TEST_CASE ("StringArray: initializer list") { const gc::StringArray a { "one", "two" }; CHECK (a.size() == 2); CHECK (a[1] == "two"); }
TEST_CASE ("StringArray: addArray and addIfNotAlreadyThere") { gc::StringArray a; a.add ("x"); gc::StringArray b { "y", "z" }; a.addArray (b); CHECK (a.size() == 3); a.addIfNotAlreadyThere ("X", true); CHECK (a.size() == 3); a.addIfNotAlreadyThere ("w"); CHECK (a.size() == 4); }
TEST_CASE ("StringArray: contains with ignoreCase") { const gc::StringArray a { "Take 1", "Take 2" }; CHECK (a.contains ("take 1", true)); CHECK_FALSE (a.contains ("take 1")); CHECK (a.contains ("Take 2")); }
TEST_CASE ("StringArray: sort and joinIntoString") { gc::StringArray a { "b", "A", "c" }; a.sort (true); CHECK (a.joinIntoString (",") == "A,b,c"); a.sort (false); CHECK (a.joinIntoString ("|") == "A|b|c"); }
TEST_CASE ("StringArray: get set remove and iteration") { gc::StringArray a { "a", "b", "c" }; CHECK (a.get (9).isEmpty()); a.set (1, "B"); CHECK (a.get (1) == "B"); a.remove (0); CHECK (a.size() == 2); a.removeString ("B"); CHECK (a.size() == 1); std::string seen; for (const auto& s : a) seen += s.toStdString(); CHECK (seen == "c"); }
TEST_CASE ("StringArray: addTokens and addLines") { gc::StringArray tokens_; tokens_.addTokens ("a b\tc"); CHECK (tokens_.size() == 3); gc::StringArray lines; lines.addLines ("one\ntwo\r\nthree"); CHECK (lines.size() == 3); CHECK (lines[2] == "three"); }
TEST_CASE ("StringArray: removeEmptyStrings and trim") { gc::StringArray a { " x ", "", "y" }; a.trim(); a.removeEmptyStrings(); CHECK (a.size() == 2); CHECK (a[0] == "x"); }

//==============================================================================
// Path POSIX rules (non-Windows only)
//==============================================================================

#if ! defined (_WIN32)
TEST_CASE ("Path: POSIX separator") { CHECK (gc::Path::getSeparatorString() == "/"); CHECK (gc::Path::getSeparatorChar() == '/'); }
TEST_CASE ("Path: POSIX absolute and relative") { CHECK (gc::Path::isAbsolutePath ("/a")); CHECK_FALSE (gc::Path::isAbsolutePath ("a/b")); CHECK_FALSE (gc::Path::isAbsolutePath ("\\a")); }
TEST_CASE ("Path: POSIX full path normalisation") { CHECK (gc::Path ("/a//b/./c/../d/").getFullPathName() == "/a/b/d"); CHECK (gc::Path ("/").getFullPathName() == "/"); CHECK (gc::Path ("rel/../x").getFullPathName() == "x"); }
TEST_CASE ("Path: POSIX backslash is an ordinary character") { CHECK (gc::Path ("/a\\b").getFileName() == "a\\b"); }
TEST_CASE ("Path: POSIX getChildFile and getParentDirectory") { CHECK (gc::Path ("/a/b").getChildFile ("c") == "/a/b/c"); CHECK (gc::Path ("/a/b").getChildFile ("/x") == "/x"); CHECK (gc::Path ("/a/b").getParentDirectory() == "/a"); CHECK (gc::Path ("/").getParentDirectory() == "/"); }
TEST_CASE ("Path: POSIX getFileNameWithoutExtension") { CHECK (gc::Path ("/a/b/c.txt").getFileNameWithoutExtension() == "c"); CHECK (gc::Path ("/a/.hidden").getFileNameWithoutExtension() == ".hidden"); }
#endif

//==============================================================================
// Time
//==============================================================================

TEST_CASE ("Time: currentTimeMillis agrees with system clock") { const auto system = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::system_clock::now().time_since_epoch()).count(); const auto ours = gc::Time::currentTimeMillis(); CHECK (std::llabs (system - ours) < 5000); }
TEST_CASE ("Time: monotonic counter advances") { const double a = gc::Time::getMillisecondCounterHiRes(); std::this_thread::sleep_for (std::chrono::milliseconds (50)); const double b = gc::Time::getMillisecondCounterHiRes(); CHECK (b > a); CHECK (b - a >= 25.0); CHECK (b - a < 2000.0); }
TEST_CASE ("Time: Time wrapper") { const auto t = gc::Time::getCurrentTime(); CHECK (std::llabs (t.toMilliseconds() - gc::Time::currentTimeMillis()) < 5000); CHECK (gc::Time (1234).toMilliseconds() == 1234); }

//==============================================================================
// AudioBuffer
//==============================================================================

TEST_CASE ("AudioBuffer: default and sized construction is zero-filled") { gc::AudioBuffer<float> empty; CHECK (empty.getNumChannels() == 0); CHECK (empty.getNumSamples() == 0); gc::AudioBuffer<float> b (2, 8); CHECK (b.getNumChannels() == 2); CHECK (b.getNumSamples() == 8); CHECK (b.getSample (0, 0) == 0.0f); CHECK (b.getSample (1, 7) == 0.0f); }
TEST_CASE ("AudioBuffer: setSize re-zeroes") { gc::AudioBuffer<float> b (1, 4); b.setSample (0, 0, 1.0f); b.setSize (2, 3); CHECK (b.getNumChannels() == 2); CHECK (b.getNumSamples() == 3); CHECK (b.getSample (0, 0) == 0.0f); }
TEST_CASE ("AudioBuffer: setSize keeps existing content when asked") { gc::AudioBuffer<float> b (2, 4); b.setSample (0, 0, 0.5f); b.setSample (0, 3, 0.25f); b.setSample (1, 1, 0.75f); b.setSize (2, 6, true); CHECK (b.getSample (0, 0) == 0.5f); CHECK (b.getSample (0, 3) == 0.25f); CHECK (b.getSample (1, 1) == 0.75f); CHECK (b.getSample (0, 5) == 0.0f); }
TEST_CASE ("AudioBuffer: write pointers read back through read pointers") { gc::AudioBuffer<float> b (2, 4); b.getWritePointer (0)[2] = 1.5f; b.getWritePointer (1, 1)[0] = -2.0f; CHECK (b.getReadPointer (0)[2] == 1.5f); CHECK (b.getReadPointer (1, 1)[0] == -2.0f); b.getWritePointer (0)[0] = 3.0f; CHECK (b.getReadPointer (0, 0)[0] == 3.0f); }
TEST_CASE ("AudioBuffer: copyFrom and clear") { gc::AudioBuffer<float> b (1, 4); const float src[] = { 1.0f, 2.0f, 3.0f, 4.0f }; b.copyFrom (0, 1, src, 2); CHECK (b.getSample (0, 1) == 1.0f); CHECK (b.getSample (0, 2) == 2.0f); CHECK (b.getSample (0, 3) == 0.0f); b.clear(); CHECK (b.getSample (0, 1) == 0.0f); b.setSample (0, 0, 5.0f); b.setSample (0, 3, 6.0f); b.clear (0, 1, 2); CHECK (b.getSample (0, 0) == 5.0f); CHECK (b.getSample (0, 3) == 6.0f); }
TEST_CASE ("AudioBuffer: copyFrom buffer overload") { gc::AudioBuffer<float> src (2, 4); src.setSample (1, 2, 7.0f); gc::AudioBuffer<float> dst (2, 4); dst.copyFrom (0, 0, src, 1, 2, 2); CHECK (dst.getSample (0, 0) == 7.0f); CHECK (dst.getSample (0, 1) == 0.0f); }
TEST_CASE ("AudioBuffer: view aliases caller memory") { float left[4] = { 1, 2, 3, 4 }; float right[4] = { 5, 6, 7, 8 }; float* planes[2] = { left, right }; gc::AudioBuffer<float> view (planes, 2, 4); CHECK (view.getSample (0, 2) == 3.0f); CHECK (view.getSample (1, 0) == 5.0f); view.setSample (1, 3, 9.0f); CHECK (right[3] == 9.0f); view.getWritePointer (0)[1] = 11.0f; CHECK (left[1] == 11.0f); view.clear(); CHECK (left[0] == 0.0f); CHECK (right[0] == 0.0f); }
TEST_CASE ("AudioBuffer: getMagnitude") { gc::AudioBuffer<float> b (2, 4); b.setSample (1, 1, -0.75f); b.setSample (1, 3, 0.5f); CHECK (b.getMagnitude (0, 0, 4) == 0.0f); CHECK (b.getMagnitude (1, 0, 4) == 0.75f); CHECK (b.getMagnitude (1, 0, 2) == 0.75f); }
TEST_CASE ("AudioBuffer: array of pointers") { gc::AudioBuffer<float> b (2, 3); float* const* ptrs = b.getArrayOfWritePointers(); REQUIRE (ptrs != nullptr); ptrs[1][2] = 4.0f; CHECK (b.getSample (1, 2) == 4.0f); const gc::AudioBuffer<float>& cb = b; CHECK (cb.getArrayOfReadPointers()[1][2] == 4.0f); }
TEST_CASE ("AudioBuffer: copy and move semantics") { gc::AudioBuffer<float> a (1, 2); a.setSample (0, 0, 1.0f); gc::AudioBuffer<float> b = a; b.setSample (0, 0, 2.0f); CHECK (a.getSample (0, 0) == 1.0f); gc::AudioBuffer<float> c = std::move (a); CHECK (c.getSample (0, 0) == 1.0f); }

//==============================================================================
// Math
//==============================================================================

TEST_CASE ("Math: clamp with explicit template") { CHECK (gc::clamp<std::int64_t> (0, 10, 5) == 5); CHECK (gc::clamp<std::int64_t> (0, 10, -1) == 0); CHECK (gc::clamp<std::int64_t> (0, 10, 11) == 10); }
TEST_CASE ("Math: minOf and maxOf") { CHECK (gc::minOf (2, 3) == 2); CHECK (gc::minOf (5, 1, 3) == 1); CHECK (gc::maxOf (2, 3) == 3); CHECK (gc::maxOf (5, 1, 3) == 5); }
TEST_CASE ("Math: ignoreUnused accepts mixed arguments") { int x = 1; double y = 2.0; const char* z = "z"; gc::ignoreUnused (x, y, z); CHECK (x == 1); }
TEST_CASE ("Math: MathConstants twoPi") { CHECK (gc::MathConstants<float>::twoPi == doctest::Approx (6.2831853f)); CHECK (gc::MathConstants<double>::pi == doctest::Approx (3.141592653589793)); }

//==============================================================================
// Story 43: gc::var / gc::DynamicObject / gc::Json / gc::Xml / gc::Zip
//==============================================================================

std::string epic3Path (const char* set, const char* name)
{
    return (fs::path (GC_EPIC3_FIXTURES_DIR) / set / name).string();
}

std::string readEpic3Bytes (const char* set, const char* name)
{
    std::ifstream in (epic3Path (set, name), std::ios::binary);
    REQUIRE (in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string stripOneTrailingNewline (std::string text)
{
    if (! text.empty() && text.back() == '\n')
        text.pop_back();
    return text;
}

std::string escapeForFixture (const std::string& text)
{
    std::string out;
    for (const unsigned char c : text)
    {
        if (c == '\\')
        {
            out += "\\\\";
        }
        else if (c == '\n')
        {
            out += "\\n";
        }
        else if (c == '\r')
        {
            out += "\\r";
        }
        else if (c == '\t')
        {
            out += "\\t";
        }
        else if (c < 0x20 || c == 0x7f)
        {
            char buffer[8];
            std::snprintf (buffer, sizeof buffer, "\\x%02x", static_cast<unsigned> (c));
            out += buffer;
        }
        else
        {
            out.push_back (static_cast<char> (c));
        }
    }
    return out;
}

gc::var makeJsonFixtureTree()
{
    auto* root = new gc::DynamicObject();
    root->setProperty ("intPositive", static_cast<std::int64_t> (42));
    root->setProperty ("intNegative", static_cast<std::int64_t> (-7));
    root->setProperty ("intZero", static_cast<std::int64_t> (0));
    root->setProperty ("int64Large", static_cast<std::int64_t> (9007199254740993LL));
    root->setProperty ("boolTrue", true);
    root->setProperty ("boolFalse", false);
    root->setProperty ("emptyString", gc::String());
    root->setProperty ("plain", "hello world");
    root->setProperty ("quoted", "say \"hi\"");
    root->setProperty ("backslash", "a\\b");
    root->setProperty ("newline", "line1\nline2");
    root->setProperty ("crlf", "line1\r\nline2");
    root->setProperty ("tab", "a\tb");
    root->setProperty ("controlChars", gc::String ("\x01\x08\x0c\x1f"));
    root->setProperty ("del", gc::String ("a\x7f" "b"));
    root->setProperty ("slash", "a/b");
    root->setProperty ("nonAscii",
                       gc::String::fromUTF8 ("caf\xc3\xa9 \xe2\x82\xac \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e \xf0\x9f\x8e\xb9"));

    gc::Array<gc::var> mixed;
    mixed.add (static_cast<std::int64_t> (1));
    mixed.add (static_cast<std::int64_t> (-2));
    mixed.add ("three");
    mixed.add (true);
    root->setProperty ("mixedArray", mixed);

    gc::Array<gc::var> emptyArray;
    root->setProperty ("emptyArray", emptyArray);

    auto* nested = new gc::DynamicObject();
    nested->setProperty ("innerInt", static_cast<std::int64_t> (7));
    nested->setProperty ("innerString", "x");
    root->setProperty ("nestedObject", gc::var (nested));

    gc::Array<gc::var> objects;
    auto* first = new gc::DynamicObject();
    first->setProperty ("id", static_cast<std::int64_t> (1));
    first->setProperty ("name", "one");
    auto* second = new gc::DynamicObject();
    second->setProperty ("id", static_cast<std::int64_t> (2));
    second->setProperty ("name", "two");
    objects.add (gc::var (first));
    objects.add (gc::var (second));
    root->setProperty ("arrayOfObjects", objects);

    auto* emptyObject = new gc::DynamicObject();
    root->setProperty ("emptyObject", gc::var (emptyObject));

    gc::Array<gc::var> nestedArrays;
    gc::Array<gc::var> innerA;
    innerA.add (static_cast<std::int64_t> (1));
    innerA.add (static_cast<std::int64_t> (2));
    gc::Array<gc::var> innerB;
    innerB.add ("x");
    nestedArrays.add (innerA);
    nestedArrays.add (innerB);
    root->setProperty ("nestedArrays", nestedArrays);

    return gc::var (root);
}

std::string dumpXmlForFixture (const gc::XmlElement& element, int depth)
{
    std::string text;
    const std::string indent (static_cast<std::size_t> (depth) * 2, ' ');
    if (element.isTextElement())
        return indent + "#text \"" + escapeForFixture (element.getText().toStdString()) + "\"\n";

    text += indent + "<" + element.getTagName().toStdString() + ">";
    for (int i = 0; i < element.getNumAttributes(); ++i)
        text += " " + element.getAttributeName (i).toStdString() + "=\""
                + escapeForFixture (element.getAttributeValue (i).toStdString()) + "\"";
    text += " allSubText=\"" + escapeForFixture (element.getAllSubText().toStdString()) + "\"\n";
    for (const auto* child : element.getChildIterator())
        if (child != nullptr)
            text += dumpXmlForFixture (*child, depth + 1);
    return text;
}

TEST_CASE ("var: tags, predicates, conversions and the compile-time no-double rule")
{
    static_assert (! std::is_constructible_v<gc::var, double>, "floating point is refused at compile time");
    static_assert (! std::is_constructible_v<gc::var, float>, "floating point is refused at compile time");
    static_assert (std::is_constructible_v<gc::var, int>, "integers construct");
    static_assert (std::is_constructible_v<gc::var, std::int64_t>, "int64 constructs");
    static_assert (std::is_constructible_v<gc::var, bool>, "bools construct");
    static_assert (std::is_constructible_v<gc::var, const char*>, "strings construct");

    const gc::var voidVar;
    CHECK (voidVar.isVoid());
    CHECK_FALSE (voidVar.isInt());
    CHECK (voidVar.toString() == "");

    const gc::var boolVar (true);
    CHECK (boolVar.isBool());
    CHECK (boolVar.toBool());
    CHECK (boolVar.toInt64() == 1);
    CHECK (boolVar.toString() == "1");
    CHECK_FALSE (gc::var (false).toBool());

    const gc::var intVar (static_cast<std::int64_t> (9007199254740993LL));
    CHECK (intVar.isInt());
    CHECK (intVar.isInt64());
    CHECK (intVar.toInt64() == 9007199254740993LL);
    CHECK ((int) gc::var (42) == 42);
    CHECK ((long long) gc::var (-7) == -7);
    CHECK (intVar.toString() == "9007199254740993");

    const gc::var stringVar ("hello");
    CHECK (stringVar.isString());
    CHECK (stringVar.toString() == "hello");
    CHECK (gc::var ("42").toInt64() == 42);
    CHECK (stringVar == "hello");
    CHECK (stringVar == gc::String ("hello"));
    CHECK (stringVar != "world");

    CHECK_FALSE (intVar == stringVar);
    CHECK (gc::var (7) == gc::var (7));
    CHECK (gc::var (7) != gc::var (8));
}

TEST_CASE ("var: shallow copies share arrays and objects; clone() is deep")
{
    gc::Array<gc::var> items;
    items.add (static_cast<std::int64_t> (1));
    items.add (static_cast<std::int64_t> (2));
    gc::var arrayVar (items);
    REQUIRE (arrayVar.isArray());
    REQUIRE (arrayVar.getArray() != nullptr);
    CHECK (arrayVar.getArray()->size() == 2);

    gc::var shallow = arrayVar;
    REQUIRE (shallow.getArray() == arrayVar.getArray());
    (*shallow.getArray())[0] = gc::var (99);
    CHECK ((*arrayVar.getArray())[0].toInt64() == 99);

    gc::var deep = arrayVar.clone();
    REQUIRE (deep.getArray() != arrayVar.getArray());
    (*deep.getArray())[1] = gc::var (5);
    CHECK ((*arrayVar.getArray())[1].toInt64() == 2);
    CHECK ((*deep.getArray())[1].toInt64() == 5);

    auto* object = new gc::DynamicObject();
    object->setProperty ("name", "one");
    gc::var objectVar (object);
    gc::var objectShallow = objectVar;
    REQUIRE (objectShallow.getDynamicObject() == objectVar.getDynamicObject());
    gc::var objectDeep = objectVar.clone();
    REQUIRE (objectDeep.getDynamicObject() != objectVar.getDynamicObject());
    objectDeep.getDynamicObject()->setProperty ("name", "two");
    CHECK (objectVar.getDynamicObject()->getProperty ("name").toString() == "one");
    CHECK (objectDeep.getDynamicObject()->getProperty ("name").toString() == "two");
    CHECK_FALSE (objectVar == objectDeep);
    CHECK (objectVar == objectShallow);
}

TEST_CASE ("DynamicObject: insertion order, replace, remove, clear, defaults and equality")
{
    gc::DynamicObject object;
    object.setProperty ("first", 1);
    object.setProperty ("second", "two");
    object.setProperty ("third", true);
    REQUIRE (object.getProperties().size() == 3);
    CHECK (object.getProperties()[0].name == "first");
    CHECK (object.getProperties()[1].name == "second");
    CHECK (object.getProperties()[2].name == "third");

    // Replacing keeps the original position.
    object.setProperty ("second", 22);
    CHECK (object.getProperties()[1].name == "second");
    CHECK (object.getProperty ("second").toInt64() == 22);

    CHECK (object.hasProperty ("first"));
    CHECK_FALSE (object.hasProperty ("missing"));
    CHECK (object.getProperty ("missing").isVoid());
    CHECK (object.getProperty ("missing", gc::var (0)).toInt64() == 0);
    CHECK (object.getProperty ("first", gc::var (0)).toInt64() == 1);

    const gc::var objectVar (new gc::DynamicObject (object));
    CHECK (objectVar["second"].toInt64() == 22);
    CHECK (objectVar["missing"].isVoid());
    CHECK (objectVar.getProperty ("third", gc::var (false)).toBool());
    CHECK (objectVar.hasProperty ("first"));
    CHECK ((gc::var (5))["first"].isVoid());

    object.removeProperty ("second");
    REQUIRE (object.getProperties().size() == 2);
    CHECK (object.getProperties()[0].name == "first");
    CHECK (object.getProperties()[1].name == "third");
    CHECK_FALSE (object.hasProperty ("second"));

    auto copy = object.clone();
    REQUIRE (copy->equals (object));
    copy->setProperty ("fourth", 4);
    CHECK_FALSE (copy->equals (object));
    CHECK (copy->hasProperty ("fourth"));

    object.clear();
    CHECK (object.getProperties().empty());
}

TEST_CASE ("Json: the story-40 tree fixtures are reproduced byte for byte")
{
    const gc::var tree = makeJsonFixtureTree();
    const auto oneLine = stripOneTrailingNewline (readEpic3Bytes ("json", "vars-one-line.json"));
    const auto indented = stripOneTrailingNewline (readEpic3Bytes ("json", "vars-indented.json"));
    CHECK (gc::Json::toString (tree, true).toStdString() == oneLine);
    CHECK (gc::Json::toString (tree, false).toStdString() == indented);
}

TEST_CASE ("Json: the story-40 scalar rows are reproduced byte for byte")
{
    std::map<std::string, gc::String> actual;
    actual["toString(var(), true)"] = gc::Json::toString (gc::var(), true);
    actual["toString(var(), false)"] = gc::Json::toString (gc::var(), false);

    gc::Array<gc::var> arrayRoot;
    arrayRoot.add (static_cast<std::int64_t> (1));
    arrayRoot.add ("a");
    arrayRoot.add (false);
    actual["toString(arrayRoot, true)"] = gc::Json::toString (gc::var (arrayRoot), true);
    actual["toString(arrayRoot, false)"] = gc::Json::toString (gc::var (arrayRoot), false);
    actual["toString(int, true)"] = gc::Json::toString (gc::var (static_cast<std::int64_t> (42)), true);
    actual["toString(string, true)"] = gc::Json::toString (gc::var ("x"), true);
    actual["toString(bool, true)"] = gc::Json::toString (gc::var (true), true);

    const std::string tsv = readEpic3Bytes ("json", "scalars.tsv");
    std::istringstream lines (tsv);
    std::string line;
    int rows = 0;
    while (std::getline (lines, line))
    {
        if (line.empty())
            continue;
        std::string key, value;
        splitLine (line, key, value, true);
        REQUIRE (actual.count (key) == 1);
        INFO (key);
        CHECK (actual[key].toStdString() == value);
        ++rows;
    }
    CHECK (rows == 7);
}

TEST_CASE ("Json: the story-40 container fixtures (serialise, indented, after undo) match byte for byte")
{
    gc::core::project::ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto push = [&stack] (std::unique_ptr<gc::core::undo::UndoCommand> command)
    {
        const auto status = stack.push (std::move (command));
        REQUIRE_MESSAGE (status.ok, status.reason.toStdString());
    };

    push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000));
    push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (gc::core::kDefaultCaptureVelocity,
                                                                   gc::core::kCaptureTierHardVelocity));
    push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (gc::core::kDefaultPatternLength, 32));
    push (std::make_unique<gc::core::undo::SetSwingCommand> (gc::core::kDefaultSwingPercent, 58));
    push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (100, 75));

    const gc::String pushesText = gc::core::project::Container::serialise (doc, &stack);
    CHECK (pushesText.toStdString()
           == stripOneTrailingNewline (readEpic3Bytes ("json", "container-pushes.json")));

    const gc::var parsed = gc::Json::parse (pushesText);
    REQUIRE (parsed.isObject());
    CHECK (gc::Json::toString (parsed, false).toStdString()
           == stripOneTrailingNewline (readEpic3Bytes ("json", "container-pushes-indented.json")));

    REQUIRE (stack.undo().ok);
    CHECK (gc::core::project::Container::serialise (doc, &stack).toStdString()
           == stripOneTrailingNewline (readEpic3Bytes ("json", "container-after-undo.json")));
}

TEST_CASE ("Json: every story-40 JSON fixture parses and re-serialises identically in both modes")
{
    const char* oneLineFiles[] = { "vars-one-line.json", "container-pushes.json", "container-after-undo.json" };
    for (const char* name : oneLineFiles)
    {
        const std::string text = stripOneTrailingNewline (readEpic3Bytes ("json", name));
        gc::var parsed;
        gc::String error;
        INFO (name);
        INFO (error.toStdString());
        REQUIRE (gc::Json::parse (gc::String (text), parsed, error));
        CHECK (gc::Json::toString (parsed, true).toStdString() == text);

        const gc::String indented = gc::Json::toString (parsed, false);
        gc::var reparsed;
        REQUIRE (gc::Json::parse (indented, reparsed, error));
        CHECK (reparsed == parsed);
        CHECK (gc::Json::toString (reparsed, true).toStdString() == text);
    }

    const char* indentedFiles[] = { "vars-indented.json", "container-pushes-indented.json" };
    for (const char* name : indentedFiles)
    {
        const std::string text = stripOneTrailingNewline (readEpic3Bytes ("json", name));
        gc::var parsed;
        gc::String error;
        INFO (name);
        INFO (error.toStdString());
        REQUIRE (gc::Json::parse (gc::String (text), parsed, error));
        CHECK (gc::Json::toString (parsed, false).toStdString() == text);

        const gc::String oneLine = gc::Json::toString (parsed, true);
        gc::var reparsed;
        REQUIRE (gc::Json::parse (oneLine, reparsed, error));
        CHECK (reparsed == parsed);
    }
}

TEST_CASE ("Json: the parser accepts the documented shapes and preserves key order")
{
    gc::var parsed;
    gc::String error;

    REQUIRE (gc::Json::parse ("{}", parsed, error));
    CHECK (parsed.isObject());
    CHECK (parsed.getDynamicObject()->getProperties().empty());

    REQUIRE (gc::Json::parse ("[]", parsed, error));
    CHECK (parsed.isArray());
    CHECK (parsed.getArray()->size() == 0);

    REQUIRE (gc::Json::parse (" { \"b\" : 1 , \"a\" : [ true , false , null ] , \"c\" : { \"d\" : \"x\" } } ",
                              parsed, error));
    REQUIRE (parsed.isObject());
    const auto& properties = parsed.getDynamicObject()->getProperties();
    REQUIRE (properties.size() == 3);
    CHECK (properties[0].name == "b");
    CHECK (properties[1].name == "a");
    CHECK (properties[2].name == "c");
    CHECK (properties[0].value.toInt64() == 1);
    CHECK (properties[1].value.getArray()->size() == 3);
    CHECK ((*properties[1].value.getArray())[0].toBool());
    CHECK_FALSE ((*properties[1].value.getArray())[1].toBool());
    CHECK ((*properties[1].value.getArray())[2].isVoid());
    CHECK (properties[2].value["d"].toString() == "x");

    // Integer limits and -0.
    REQUIRE (gc::Json::parse ("[9223372036854775807, -9223372036854775808, -0, 0]", parsed, error));
    CHECK ((*parsed.getArray())[0].toInt64() == 9223372036854775807LL);
    CHECK ((*parsed.getArray())[1].toInt64() == (-9223372036854775807LL - 1));
    CHECK ((*parsed.getArray())[2].toInt64() == 0);
    CHECK ((*parsed.getArray())[3].toInt64() == 0);

    // Escapes, including a surrogate pair (U+1F3B9) and raw DEL.
    REQUIRE (gc::Json::parse ("[\"\\\" \\\\ \\/ \\b \\f \\n \\r \\t \\u0041 \\ud83c\\udfb9 \x7f\"]", parsed, error));
    const gc::String escaped = (*parsed.getArray())[0].toString();
    CHECK (escaped.toStdString() == "\" \\ / \b \f \n \r \t A \xf0\x9f\x8e\xb9 \x7f");

    const std::string nested256 = std::string (256, '[') + std::string (256, ']');
    REQUIRE (gc::Json::parse (gc::String (nested256), parsed, error));
    CHECK (parsed.isArray());
}

TEST_CASE ("Json: the parser refuses malformed input (never repairs)")
{
    const char* refusals[] = {
        "",
        "   ",
        "null",
        "true",
        "42",
        "\"x\"",
        "{} x",
        "[] []",
        "{",
        "{\"a\": 1,}",
        "[1,]",
        "{\"a\":}",
        "{a: 1}",
        "{'a': 1}",
        "['x']",
        "{\"\": 1}",
        "{\"a\": 1, \"a\": 2}",
        "{\"a\": 01}",
        "{\"a\": -01}",
        "{\"a\": 1.5}",
        "{\"a\": 1e3}",
        "{\"a\": 1E3}",
        "{\"a\": 9223372036854775808}",
        "{\"a\": -9223372036854775809}",
        "{\"a\": 1abc}",
        "{\"a\": +1}",
        "{\"a\": \"\\q\"}",
        "{\"a\": \"\\u0000\"}",
        "{\"a\": \"\\ud800\"}",
        "{\"a\": \"\\udc00\"}",
        "{\"a\": \"\\ud800\\u0041\"}",
        "{\"a\": \"raw\ncontrol\"}",
        "{\"a\": \"unterminated}",
        "{\"a\": \"\\u12\"}",
        "\v{}",
    };

    for (const char* text : refusals)
    {
        gc::var result;
        gc::String error;
        INFO (text);
        CHECK_FALSE (gc::Json::parse (gc::String (text), result, error));
        CHECK (result.isVoid());
        CHECK (error.isNotEmpty());
        CHECK (gc::Json::parse (gc::String (text)).isVoid());
    }

    // 257 nested arrays exceed the 256-level cap.
    const std::string nested257 = std::string (257, '[') + std::string (257, ']');
    gc::var result;
    gc::String error;
    CHECK_FALSE (gc::Json::parse (gc::String (nested257), result, error));
    CHECK (error.isNotEmpty());
}

TEST_CASE ("Xml: the story-40 fixtures parse and re-dump exactly as parsed.txt records")
{
    const std::string expectedReport = readEpic3Bytes ("xml", "parsed.txt");
    const char* fixtures[] = { "alpha-kit.xpm", "beta-kit.xpm", "nested-kit.xpm",
                               "entities-and-comments.xpm", "malformed.xpm" };
    for (const char* name : fixtures)
    {
        const std::string text = readEpic3Bytes ("xml", name);
        INFO (name);
        const std::string marker = std::string ("== ") + name + " ==\n";
        const std::size_t start = expectedReport.find (marker);
        REQUIRE (start != std::string::npos);
        const std::size_t bodyStart = start + marker.size();
        const std::size_t nextMarker = expectedReport.find ("== ", bodyStart);
        const std::string block = expectedReport.substr (bodyStart, nextMarker == std::string::npos ? std::string::npos
                                                                                                    : nextMarker - bodyStart);

        gc::String error;
        const auto parsed = gc::XmlDocument::parse (gc::String (text), error);
        if (name == std::string ("malformed.xpm"))
        {
            CHECK (block.rfind ("parse: failed", 0) == 0);
            CHECK (parsed == nullptr);
            CHECK (error.isNotEmpty());
            continue;
        }

        REQUIRE_MESSAGE (parsed != nullptr, error.toStdString());
        std::string dump;
        dump += "parse: ok\n";
        dump += "tag: " + parsed->getTagName().toStdString() + "\n";
        dump += "rootAttributes: " + std::to_string (parsed->getNumAttributes()) + "\n";
        dump += "rootChildren: " + std::to_string (parsed->getNumChildElements()) + "\n";
        dump += "tree:\n";
        dump += dumpXmlForFixture (*parsed, 0);
        const std::string expectedPrefix = dump;
        CHECK (block.rfind (expectedPrefix, 0) == 0);
    }
}

TEST_CASE ("Xml: entities, comments, CDATA, whitespace and CR normalisation")
{
    {
        const auto element = gc::XmlDocument::parse (
            gc::String ("<?xml version=\"1.0\"?>\n<!-- before -->\n"
                        "<root type=\"Drum\" name='A &amp; B &lt;c&gt; &quot;d&quot; &apos;e&apos;'>"
                        "<a>&#65;&#x42;&#X43; &AMP;</a>"
                        "<b><![CDATA[Raw <text> & stuff]]></b>"
                        "<c>en<!-- gone -->de</c>"
                        "<d>  keep  </d>"
                        "<e>line1\r\nline2\rline3</e>"
                        "<f>   </f>"
                        "<g/>"
                        "</root><ignored/>"));
        REQUIRE (element != nullptr);
        CHECK (element->getTagName() == "root");
        CHECK (element->getNumAttributes() == 2);
        CHECK (element->getAttributeName (0) == "type");
        CHECK (element->getAttributeValue (0) == "Drum");
        CHECK (element->getStringAttribute ("name") == "A & B <c> \"d\" 'e'");
        CHECK (element->getStringAttribute ("missing").isEmpty());
        CHECK (element->getNumChildElements() == 7);

        CHECK (element->getChildByName ("a")->getAllSubText() == "ABC &");
        CHECK (element->getChildByName ("b")->getAllSubText() == "Raw <text> & stuff");
        CHECK (element->getChildByName ("c")->getAllSubText() == "ende");
        CHECK (element->getChildByName ("c")->getNumChildElements() == 1);
        CHECK (element->getChildByName ("d")->getAllSubText() == "  keep  ");
        CHECK (element->getChildByName ("e")->getAllSubText() == "line1\nline2\nline3");
        CHECK (element->getChildByName ("f")->getNumChildElements() == 0);
        const auto* g = element->getChildByName ("g");
        REQUIRE (g != nullptr);
        CHECK (g->getNumChildElements() == 0);
        CHECK (element->getChildElement (0) == element->getChildByName ("a"));
        CHECK (element->getChildElement (99) == nullptr);
        CHECK (element->getChildByName ("missing") == nullptr);
        CHECK (element->getChildByName ("a")->isTextElement() == false);
        CHECK (element->getChildByName ("a")->getChildElement (0)->isTextElement());
    }

    {
        const auto element = gc::XmlDocument::parse (
            gc::String ("<!DOCTYPE root [ <!ELEMENT root ANY> ]>\n<root n=\"17\" x=\"0.5\" bad=\"abc\"/>"));
        REQUIRE (element != nullptr);
        CHECK (element->getIntAttribute ("n") == 17);
        CHECK (element->getIntAttribute ("missing") == 0);
        CHECK (element->getIntAttribute ("missing", 5) == 5);
        CHECK (element->getIntAttribute ("bad") == 0);
        CHECK (element->getDoubleAttribute ("x") == doctest::Approx (0.5));
        CHECK (element->getDoubleAttribute ("missing", 1.5) == doctest::Approx (1.5));
    }
}

TEST_CASE ("Xml: malformed input refuses and the nesting cap holds at 256")
{
    const char* refusals[] = {
        "",
        "not xml",
        "<a>",
        "<a><b></a></b>",
        "<a><b></b>",
        "<a x=\"1></a>",
        "<a x=1></a>",
        "<a x></a>",
        "<a>&nope;</a>",
        "<a><!-- unterminated</a>",
        "<a><![CDATA[unterminated</a>",
        "<a><b></c></a>",
        "<?xml version=\"1.0\"",
        "<!DOCTYPE root",
        "<a>text",
        "<a>&#x110000;</a>",
        "<a>&#xD800;</a>",
        "<a>&#9999999999999;</a>",
    };

    for (const char* text : refusals)
    {
        gc::String error;
        INFO (text);
        const auto element = gc::XmlDocument::parse (gc::String (text), error);
        CHECK (element == nullptr);
        CHECK (error.isNotEmpty());
    }

    std::string nested = [&]
    {
        std::string s;
        for (int i = 0; i < 256; ++i)
            s += "<a>";
        for (int i = 0; i < 256; ++i)
            s += "</a>";
        return s;
    }();

    REQUIRE (gc::XmlDocument::parse (gc::String (nested)) != nullptr);
    nested.insert (0, "<a>");
    nested += "</a>";
    CHECK (gc::XmlDocument::parse (gc::String (nested)) == nullptr);
}
