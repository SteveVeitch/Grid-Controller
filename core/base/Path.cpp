// Story 42 (Epic 3): gc::Path implementation.
#include "base/Path.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace gc
{
namespace
{
    bool isWindowsHost()
    {
#if defined (_WIN32)
        return true;
#else
        return false;
#endif
    }

    String currentDriveRoot()
    {
        std::string raw;
#if defined (_MSC_VER)
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s (&value, &length, "SystemDrive") == 0 && value != nullptr)
        {
            raw = value;
            std::free (value);
        }
#else
        if (const char* value = std::getenv ("SystemDrive"))
        {
            raw = value;
        }
#endif
        if (! raw.empty())
        {
            const String drive (raw);
            if (drive.length() >= 2 && drive[1] == ':')
            {
                return drive.substring (0, 2).toUpperCase();
            }
        }
        return "C:";
    }

    struct ParsedPath
    {
        std::string root;              // "C:", "\\\\server\\share", "/" or empty (relative)
        std::vector<std::string> parts;
    };

    std::vector<std::string> splitOn (const std::string& text, char separator)
    {
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (start <= text.size())
        {
            const std::size_t found = text.find (separator, start);
            const std::size_t end = found == std::string::npos ? text.size() : found;
            if (end > start)
            {
                parts.push_back (text.substr (start, end - start));
            }
            if (found == std::string::npos)
            {
                break;
            }
            start = found + 1;
        }
        return parts;
    }

    void resolveParts (const std::vector<std::string>& rawParts, std::vector<std::string>& outParts)
    {
        outParts.clear();
        for (const auto& part : rawParts)
        {
            if (part == "." || part.empty())
            {
                continue;
            }
            if (part == "..")
            {
                if (! outParts.empty())
                {
                    outParts.pop_back();
                }
                continue;
            }
            outParts.push_back (part);
        }
    }

    ParsedPath parseWindows (const std::string& input, bool resolveDriveRoot)
    {
        ParsedPath result;
        std::string text = input;
        for (auto& c : text)
        {
            if (c == '/')
            {
                c = '\\';
            }
        }

        std::string remainder;
        if (text.size() >= 2 && text[0] == '\\' && text[1] == '\\')
        {
            // UNC: \\server\share\...
            std::size_t pos = 2;
            std::string server;
            while (pos < text.size() && text[pos] != '\\')
            {
                server.push_back (text[pos++]);
            }
            while (pos < text.size() && text[pos] == '\\')
            {
                ++pos;
            }
            std::string share;
            while (pos < text.size() && text[pos] != '\\')
            {
                share.push_back (text[pos++]);
            }
            while (pos < text.size() && text[pos] == '\\')
            {
                ++pos;
            }
            result.root = "\\\\" + server + "\\" + share;
            remainder = text.substr (pos);
        }
        else if (text.size() >= 2 && text[1] == ':')
        {
            result.root = text.substr (0, 2);
            if (result.root.size() == 2 && result.root[0] >= 'a' && result.root[0] <= 'z')
            {
                result.root[0] = static_cast<char> (result.root[0] - 'a' + 'A');
            }
            std::size_t pos = 2;
            while (pos < text.size() && text[pos] == '\\')
            {
                ++pos;
            }
            remainder = text.substr (pos);
        }
        else if (! text.empty() && text[0] == '\\')
        {
            result.root = resolveDriveRoot ? currentDriveRoot().toStdString() : std::string();
            std::size_t pos = 1;
            while (pos < text.size() && text[pos] == '\\')
            {
                ++pos;
            }
            remainder = text.substr (pos);
        }
        else
        {
            remainder = text;
        }

        std::vector<std::string> rawParts;
        if (! remainder.empty())
        {
            rawParts = splitOn (remainder, '\\');
        }
        resolveParts (rawParts, result.parts);
        return result;
    }

    ParsedPath parsePosix (const std::string& text)
    {
        ParsedPath result;
        std::string remainder = text;
        if (! text.empty() && text[0] == '/')
        {
            result.root = "/";
            std::size_t pos = 1;
            while (pos < text.size() && text[pos] == '/')
            {
                ++pos;
            }
            remainder = text.substr (pos);
        }
        std::vector<std::string> rawParts = splitOn (remainder, '/');
        resolveParts (rawParts, result.parts);
        return result;
    }

    ParsedPath parsePlatform (const std::string& text, bool resolveDriveRoot)
    {
        return isWindowsHost() ? parseWindows (text, resolveDriveRoot) : parsePosix (text);
    }

    String buildPlatform (const ParsedPath& parsed)
    {
        if (isWindowsHost())
        {
            std::string out = parsed.root;
            for (const auto& part : parsed.parts)
            {
                if (! out.empty() && out.back() != '\\')
                {
                    out.push_back ('\\');
                }
                out += part;
            }
            return String (out);
        }

        std::string out = parsed.root;
        for (std::size_t i = 0; i < parsed.parts.size(); ++i)
        {
            if (i > 0 || out.empty() || out.back() != '/')
            {
                out.push_back ('/');
            }
            out += parsed.parts[i];
        }
        if (out.empty())
        {
            out = ".";
        }
        return String (out);
    }

    std::string componentName (const ParsedPath& parsed)
    {
        if (! parsed.parts.empty())
        {
            return parsed.parts.back();
        }
        if (isWindowsHost() && parsed.root.rfind ("\\\\", 0) == 0)
        {
            const auto slash = parsed.root.rfind ('\\');
            if (slash != std::string::npos && slash + 1 < parsed.root.size())
            {
                return parsed.root.substr (slash + 1);
            }
        }
        return parsed.root;
    }
} // namespace

String Path::normalized() const
{
    return buildPlatform (parsePlatform (path_.toStdString(), true));
}

String Path::getSeparatorString()
{
    return isWindowsHost() ? "\\" : "/";
}

char Path::getSeparatorChar()
{
    return isWindowsHost() ? '\\' : '/';
}

bool Path::isAbsolutePath (const String& path)
{
    const auto& text = path.stdString();
    if (isWindowsHost())
    {
        if (text.size() >= 2 && text[0] == '\\' && text[1] == '\\')
        {
            return true;
        }
        if (text.size() >= 2 && text[1] == ':')
        {
            return true;
        }
        return ! text.empty() && (text[0] == '\\' || text[0] == '/');
    }
    return ! text.empty() && text[0] == '/';
}

String Path::getFullPathName() const
{
    const String result = normalized();
    return result.isEmpty() ? String (".") : result;
}

Path Path::getChildFile (const String& relativeOrAbsolutePath) const
{
    const String child = relativeOrAbsolutePath;
    if (child.isEmpty())
    {
        return *this;
    }

    const bool windows = isWindowsHost();
    const char separator = windows ? '\\' : '/';
    const String childFull = Path (child).getFullPathName();
    if (isAbsolutePath (child))
    {
        return Path (childFull);
    }

    if (windows)
    {
        const std::string& raw = child.stdString();
        if (! raw.empty() && raw[0] == '\\' && ! (raw.size() >= 2 && raw[1] == '\\'))
        {
            // A single leading separator resolves against this path's root.
            const ParsedPath base = parseWindows (normalized().toStdString(), true);
            ParsedPath rooted = parseWindows (raw, true);
            rooted.root = base.root;
            return Path (buildPlatform (rooted));
        }
    }

    const String base = normalized();
    if (base.isEmpty() || base == ".")
    {
        return Path (childFull);
    }
    if (base == "/" && separator == '/')
    {
        return Path (base + childFull);
    }
    return Path (base + separator + child);
}

Path Path::getSiblingFile (const String& fileName) const
{
    return getParentDirectory().getChildFile (fileName);
}

Path Path::getParentDirectory() const
{
    const std::string text = normalized().toStdString();
    ParsedPath parsed = parsePlatform (text, true);
    if (! parsed.parts.empty())
    {
        parsed.parts.pop_back();
    }
    String result = buildPlatform (parsed);
    if (result.isEmpty())
    {
        result = parsed.root;
    }
    return Path (result);
}

String Path::getFileName() const
{
    const std::string text = normalized().toStdString();
    return String (componentName (parsePlatform (text, true)));
}

String Path::getFileNameWithoutExtension() const
{
    const String name = getFileName();
    const int dot = name.lastIndexOfChar ('.');
    if (dot > 0)
    {
        return name.substring (0, dot);
    }
    return name;
}

String Path::getFileExtension() const
{
    const String name = getFileName();
    const int dot = name.lastIndexOfChar ('.');
    if (dot > 0 && dot + 1 < name.length())
    {
        return name.substring (dot);
    }
    return String();
}
} // namespace gc
