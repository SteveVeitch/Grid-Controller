// Story 43 (Epic 3): gc::Json implementation (own parser and writer).
#include "base/Json.h"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace gc
{
namespace Json
{
namespace
{
//==============================================================================
// Writer
//==============================================================================
void appendSpaces (std::string& out, int count)
{
    if (count > 0)
        out.append (static_cast<std::size_t> (count), ' ');
}

void appendEscapedString (std::string& out, const gc::String& text)
{
    static const char* const hexDigits = "0123456789abcdef";
    for (const char raw : text.stdString())
    {
        if (raw == '\0')
            break;   // the toolkit's writer stopped at the terminator
        const auto c = static_cast<unsigned char> (raw);
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\t': out += "\\t";  break;
            case '\r': out += "\\r";  break;
            case '\n': out += "\\n";  break;
            default:
                if (c < 0x20)
                {
                    out += "\\u00";
                    out += hexDigits[(c >> 4) & 0xf];
                    out += hexDigits[c & 0xf];
                }
                else
                {
                    out += static_cast<char> (c);
                }
                break;
        }
    }
}

void writeValue (std::string& out, const var& value, bool oneLine, int indentLevel);

void writeArray (std::string& out, const gc::Array<var>* array, bool oneLine, int indentLevel)
{
    out += '[';
    if (array != nullptr && array->size() > 0)
    {
        if (! oneLine)
            out += "\r\n";

        const int count = array->size();
        for (int i = 0; i < count; ++i)
        {
            if (! oneLine)
                appendSpaces (out, indentLevel + 2);

            writeValue (out, (*array)[i], oneLine, indentLevel + 2);

            if (i < count - 1)
            {
                out += ',';
                if (oneLine)
                    out += ' ';
                else
                    out += "\r\n";
            }
            else if (! oneLine)
            {
                out += "\r\n";
            }
        }

        if (! oneLine)
            appendSpaces (out, indentLevel);
    }
    out += ']';
}

void writeObject (std::string& out, const DynamicObject* object, bool oneLine, int indentLevel)
{
    out += '{';
    if (! oneLine)
        out += "\r\n";

    if (object != nullptr)
    {
        const auto& properties = object->getProperties();
        const int count = static_cast<int> (properties.size());
        for (int i = 0; i < count; ++i)
        {
            const auto& property = properties[static_cast<std::size_t> (i)];
            if (! oneLine)
                appendSpaces (out, indentLevel + 2);

            out += '"';
            appendEscapedString (out, property.name);
            out += "\": ";

            writeValue (out, property.value, oneLine, indentLevel + 2);

            if (i < count - 1)
            {
                out += ',';
                if (oneLine)
                    out += ' ';
                else
                    out += "\r\n";
            }
            else if (! oneLine)
            {
                out += "\r\n";
            }
        }
    }

    if (! oneLine)
        appendSpaces (out, indentLevel);
    out += '}';
}

void writeValue (std::string& out, const var& value, bool oneLine, int indentLevel)
{
    switch (value.getType())
    {
        case var::Type::Void:
            out += "null";
            break;
        case var::Type::Bool:
            out += value.toBool() ? "true" : "false";
            break;
        case var::Type::Int:
            out += String::integerToText (value.toInt64());
            break;
        case var::Type::String:
            out += '"';
            appendEscapedString (out, value.toString());
            out += '"';
            break;
        case var::Type::Array:
            writeArray (out, value.getArray(), oneLine, indentLevel);
            break;
        case var::Type::Object:
            writeObject (out, value.getDynamicObject(), oneLine, indentLevel);
            break;
    }
}

//==============================================================================
// Parser
//==============================================================================
constexpr int kMaxNestingDepth = 256;

struct Parser
{
    explicit Parser (const std::string& textIn) : text (textIn) {}

    const std::string& text;
    std::size_t pos = 0;
    gc::String error;
    int depth = 0;

    bool fail (const char* message)
    {
        if (error.isEmpty())
            error = message;
        return false;
    }

    bool atEnd() const { return pos >= text.size(); }
    unsigned char peek() const { return pos < text.size() ? static_cast<unsigned char> (text[pos]) : 0; }

    static bool isWhitespace (unsigned char c)
    {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    }

    void skipWhitespace()
    {
        while (! atEnd() && isWhitespace (peek()))
            ++pos;
    }

    bool match (char c)
    {
        if (peek() == static_cast<unsigned char> (c))
        {
            ++pos;
            return true;
        }
        return false;
    }

    static int hexValue (unsigned char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    }

    bool parseHex4 (std::uint32_t& out)
    {
        out = 0;
        for (int i = 0; i < 4; ++i)
        {
            if (atEnd())
                return fail ("truncated unicode escape");
            const int digit = hexValue (peek());
            if (digit < 0)
                return fail ("invalid hex digit in unicode escape");
            out = (out << 4) | static_cast<std::uint32_t> (digit);
            ++pos;
        }
        return true;
    }

    static void appendUtf8 (std::string& out, std::uint32_t codePoint)
    {
        if (codePoint < 0x80)
        {
            out += static_cast<char> (codePoint);
        }
        else if (codePoint < 0x800)
        {
            out += static_cast<char> (0xc0 | (codePoint >> 6));
            out += static_cast<char> (0x80 | (codePoint & 0x3f));
        }
        else if (codePoint < 0x10000)
        {
            out += static_cast<char> (0xe0 | (codePoint >> 12));
            out += static_cast<char> (0x80 | ((codePoint >> 6) & 0x3f));
            out += static_cast<char> (0x80 | (codePoint & 0x3f));
        }
        else
        {
            out += static_cast<char> (0xf0 | (codePoint >> 18));
            out += static_cast<char> (0x80 | ((codePoint >> 12) & 0x3f));
            out += static_cast<char> (0x80 | ((codePoint >> 6) & 0x3f));
            out += static_cast<char> (0x80 | (codePoint & 0x3f));
        }
    }

    bool parseString (gc::String& out)
    {
        // The opening quote has already been consumed by the caller.
        std::string result;
        for (;;)
        {
            if (atEnd())
                return fail ("unterminated string");
            const unsigned char c = peek();
            ++pos;

            if (c == '"')
                break;

            if (c == '\\')
            {
                if (atEnd())
                    return fail ("unterminated escape");
                const unsigned char e = peek();
                ++pos;
                switch (e)
                {
                    case '"':  result += '"'; break;
                    case '\\': result += '\\'; break;
                    case '/':  result += '/'; break;
                    case 'b':  result += '\b'; break;
                    case 'f':  result += '\f'; break;
                    case 'n':  result += '\n'; break;
                    case 'r':  result += '\r'; break;
                    case 't':  result += '\t'; break;
                    case 'u':
                    {
                        std::uint32_t codeUnit = 0;
                        if (! parseHex4 (codeUnit))
                            return false;
                        if (codeUnit == 0)
                            return fail ("escaped NUL is refused");
                        if (codeUnit >= 0xd800 && codeUnit <= 0xdbff)
                        {
                            if (! match ('\\') || ! match ('u'))
                                return fail ("lone high surrogate");
                            std::uint32_t low = 0;
                            if (! parseHex4 (low))
                                return false;
                            if (low < 0xdc00 || low > 0xdfff)
                                return fail ("invalid low surrogate");
                            codeUnit = 0x10000 + ((codeUnit - 0xd800) << 10) + (low - 0xdc00);
                        }
                        else if (codeUnit >= 0xdc00 && codeUnit <= 0xdfff)
                        {
                            return fail ("lone low surrogate");
                        }
                        appendUtf8 (result, codeUnit);
                        break;
                    }
                    default:
                        return fail ("unknown escape");
                }
                continue;
            }

            if (c < 0x20)
                return fail ("raw control character in string");
            result += static_cast<char> (c);
        }

        out = gc::String (std::move (result));
        return true;
    }

    bool parseNumber (var& out)
    {
        const std::size_t start = pos;
        bool negative = false;
        if (match ('-'))
            negative = true;

        if (atEnd() || peek() < '0' || peek() > '9')
            return fail ("invalid number");

        const std::size_t digitsStart = pos;
        if (peek() == '0' && pos + 1 < text.size() && text[pos + 1] >= '0' && text[pos + 1] <= '9')
            return fail ("leading zero in number");

        std::uint64_t magnitude = 0;
        const std::uint64_t limit = negative ? (static_cast<std::uint64_t> (std::numeric_limits<std::int64_t>::max()) + 1u)
                                             : static_cast<std::uint64_t> (std::numeric_limits<std::int64_t>::max());
        while (! atEnd() && peek() >= '0' && peek() <= '9')
        {
            const std::uint64_t digit = static_cast<std::uint64_t> (peek() - '0');
            if (magnitude > (limit - digit) / 10)
                return fail ("integer overflow");
            magnitude = magnitude * 10 + digit;
            ++pos;
        }
        (void) digitsStart;

        if (! atEnd() && (peek() == '.' || peek() == 'e' || peek() == 'E'))
            return fail ("non-integer number");

        // The next byte must terminate the value.
        if (! atEnd() && ! isWhitespace (peek()) && peek() != ',' && peek() != '}' && peek() != ']')
            return fail ("invalid character after number");

        (void) start;
        std::int64_t value = 0;
        if (negative)
        {
            if (magnitude == limit)
                value = std::numeric_limits<std::int64_t>::min();
            else
                value = -static_cast<std::int64_t> (magnitude);
        }
        else
        {
            value = static_cast<std::int64_t> (magnitude);
        }

        out = var (value);
        return true;
    }

    bool parseValue (var& out)
    {
        skipWhitespace();
        if (atEnd())
            return fail ("unexpected end of input");

        const unsigned char c = peek();
        if (c == '{')
            return parseObject (out);
        if (c == '[')
            return parseArray (out);
        if (c == '"')
        {
            ++pos;
            gc::String textValue;
            if (! parseString (textValue))
                return false;
            out = var (std::move (textValue));
            return true;
        }
        if (c == '\'')
            return fail ("single-quoted string is refused");
        if (c == '-' || (c >= '0' && c <= '9'))
            return parseNumber (out);

        if (text.compare (pos, 4, "true") == 0)
        {
            pos += 4;
            out = var (true);
            return true;
        }
        if (text.compare (pos, 5, "false") == 0)
        {
            pos += 5;
            out = var (false);
            return true;
        }
        if (text.compare (pos, 4, "null") == 0)
        {
            pos += 4;
            out = var();
            return true;
        }
        return fail ("syntax error");
    }

    bool enterContainer()
    {
        if (depth >= kMaxNestingDepth)
            return fail ("objects or arrays are nested too deeply");
        ++depth;
        return true;
    }

    bool parseArray (var& out)
    {
        if (! enterContainer())
            return false;
        ++pos;   // '['
        gc::Array<var> items;
        skipWhitespace();
        if (match (']'))
        {
            --depth;
            out = var (std::move (items));
            return true;
        }
        for (;;)
        {
            skipWhitespace();
            if (atEnd())
                return fail ("unterminated array");
            if (peek() == ']')
                return fail ("trailing comma in array");
            var item;
            if (! parseValue (item))
                return false;
            items.add (std::move (item));

            skipWhitespace();
            if (match (','))
                continue;
            if (match (']'))
                break;
            return fail ("expected ',' or ']'");
        }
        --depth;
        out = var (std::move (items));
        return true;
    }

    bool parseObject (var& out)
    {
        if (! enterContainer())
            return false;
        ++pos;   // '{'
        auto* object = new DynamicObject();
        var result (object);
        skipWhitespace();
        if (match ('}'))
        {
            --depth;
            out = result;
            return true;
        }
        for (;;)
        {
            skipWhitespace();
            if (atEnd())
                return fail ("unterminated object");
            if (peek() == '}')
                return fail ("trailing comma in object");
            if (peek() != '"')
                return fail ("expected a double-quoted property name");
            ++pos;
            gc::String name;
            if (! parseString (name))
                return false;
            if (name.isEmpty())
                return fail ("empty property name");
            if (object->hasProperty (name.toRawUTF8()))
                return fail ("duplicate property name");

            skipWhitespace();
            if (! match (':'))
                return fail ("expected ':'");

            var value;
            if (! parseValue (value))
                return false;
            object->setProperty (name, value);

            skipWhitespace();
            if (match (','))
                continue;
            if (match ('}'))
                break;
            return fail ("expected ',' or '}'");
        }
        --depth;
        out = result;
        return true;
    }
};
} // namespace

bool parse (const gc::String& text, var& outResult, gc::String& outError)
{
    const std::string bytes = text.stdString();
    Parser parser (bytes);
    parser.skipWhitespace();
    if (parser.atEnd())
    {
        outError = "empty input";
        outResult = var();
        return false;
    }

    const unsigned char c = parser.peek();
    if (c != '{' && c != '[')
    {
        outError = "the top level must be an object or an array";
        outResult = var();
        return false;
    }

    var result;
    if (! parser.parseValue (result))
    {
        outError = parser.error;
        outResult = var();
        return false;
    }

    parser.skipWhitespace();
    if (! parser.atEnd())
    {
        outError = "content after the top-level value";
        outResult = var();
        return false;
    }

    outResult = result;
    outError = {};
    return true;
}

var parse (const gc::String& text)
{
    var result;
    gc::String error;
    if (! parse (text, result, error))
        return var();
    return result;
}

gc::String toString (const var& value, bool oneLine)
{
    std::string out;
    writeValue (out, value, oneLine, 0);
    return gc::String (std::move (out));
}
} // namespace Json
} // namespace gc
