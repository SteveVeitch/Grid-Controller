// Story 43 (Epic 3): gc::XmlElement / gc::XmlDocument implementation - a
// bounded own parser (elements, attributes, text, CDATA, comments, the five
// built-in entities and numeric character references, no DTD processing, no
// external entities).
#include "project/Xml.h"

#include <cstdint>
#include <string>
#include <utility>

namespace gc
{
namespace
{
const gc::String& emptyString()
{
    static const gc::String empty;
    return empty;
}

bool isXmlWhitespace (char c) noexcept
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isNameChar (char c) noexcept
{
    const auto u = static_cast<unsigned char> (c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9')
           || c == '_' || c == '-' || c == ':' || c == '.';
}

int hexDigitValue (char c) noexcept
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

bool equalsIgnoreCaseAscii (const char* text, std::size_t textLength, const char* literal)
{
    std::size_t i = 0;
    for (; literal[i] != '\0'; ++i)
    {
        if (i >= textLength)
            return false;
        char a = text[i];
        char b = literal[i];
        if (a >= 'A' && a <= 'Z')
            a = static_cast<char> (a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = static_cast<char> (b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

void appendUtf8 (std::string& out, std::uint32_t codePoint)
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

struct XmlParser
{
    explicit XmlParser (const std::string& source) : text (source) {}

    const std::string& text;
    std::size_t pos = 0;
    gc::String error;
    bool failed = false;

    bool fail (const char* message)
    {
        if (! failed)
        {
            failed = true;
            error = message;
        }
        return false;
    }

    bool atEnd() const { return pos >= text.size(); }
    char peekAt (std::size_t offset) const { return pos + offset < text.size() ? text[pos + offset] : '\0'; }
    char peek() const { return peekAt (0); }

    bool startsWith (const char* prefix) const
    {
        for (std::size_t i = 0; prefix[i] != '\0'; ++i)
            if (peekAt (i) != prefix[i])
                return false;
        return true;
    }

    void skipPlainWhitespace()
    {
        while (! atEnd() && isXmlWhitespace (text[pos]))
            ++pos;
    }

    // Skips one comment ("<!-- ... -->") or processing instruction ("<? ... ?>")
    // at the current position. Returns false when the input at pos is neither
    // or the construct is unterminated.
    bool skipIgnoredElement()
    {
        if (startsWith ("<!--"))
        {
            const std::size_t close = text.find ("-->", pos + 4);
            if (close == std::string::npos)
                return fail ("unterminated comment");
            pos = close + 3;
            return true;
        }
        if (startsWith ("<?"))
        {
            const std::size_t close = text.find ("?>", pos + 2);
            if (close == std::string::npos)
                return fail ("unterminated processing instruction");
            pos = close + 2;
            return true;
        }
        return false;
    }

    bool skipMisc()
    {
        for (;;)
        {
            skipPlainWhitespace();
            if (atEnd())
                return true;
            if (peek() == '<' && (startsWith ("<!--") || startsWith ("<?")))
            {
                if (! skipIgnoredElement())
                    return false;
                continue;
            }
            return true;
        }
    }

    bool skipDoctype()
    {
        if (! startsWith ("<!DOCTYPE"))
            return true;
        pos += 9;
        int depth = 1;
        while (depth > 0)
        {
            if (atEnd())
                return fail ("malformed DTD");
            const char c = text[pos++];
            if (c == '<')
                ++depth;
            else if (c == '>')
                --depth;
        }
        return true;
    }

    bool readEntity (std::string& out)
    {
        // pos is at '&'
        ++pos;
        if (startsWith ("amp;"))
        {
            pos += 4;
            out += '&';
            return true;
        }
        if (startsWith ("quot;"))
        {
            pos += 5;
            out += '"';
            return true;
        }
        if (startsWith ("apos;"))
        {
            pos += 5;
            out += '\'';
            return true;
        }
        if (startsWith ("lt;"))
        {
            pos += 3;
            out += '<';
            return true;
        }
        if (startsWith ("gt;"))
        {
            pos += 3;
            out += '>';
            return true;
        }

        if (peek() != '#')
        {
            // The five built-in names are case-insensitive.
            const std::size_t semi = text.find (';', pos);
            if (semi == std::string::npos)
                return fail ("unterminated entity");
            const std::size_t nameLength = semi - pos;
            if (equalsIgnoreCaseAscii (text.c_str() + pos, nameLength, "amp"))
            {
                pos = semi + 1;
                out += '&';
                return true;
            }
            if (equalsIgnoreCaseAscii (text.c_str() + pos, nameLength, "quot"))
            {
                pos = semi + 1;
                out += '"';
                return true;
            }
            if (equalsIgnoreCaseAscii (text.c_str() + pos, nameLength, "apos"))
            {
                pos = semi + 1;
                out += '\'';
                return true;
            }
            if (equalsIgnoreCaseAscii (text.c_str() + pos, nameLength, "lt"))
            {
                pos = semi + 1;
                out += '<';
                return true;
            }
            if (equalsIgnoreCaseAscii (text.c_str() + pos, nameLength, "gt"))
            {
                pos = semi + 1;
                out += '>';
                return true;
            }
            return fail ("unknown entity");
        }

        ++pos;   // '#'
        std::uint32_t codePoint = 0;
        if (peek() == 'x' || peek() == 'X')
        {
            ++pos;
            int digits = 0;
            while (! atEnd() && peek() != ';')
            {
                const int value = hexDigitValue (text[pos]);
                if (value < 0 || ++digits > 8)
                    return fail ("illegal numeric character reference");
                codePoint = (codePoint << 4) | static_cast<std::uint32_t> (value);
                ++pos;
            }
            if (digits == 0 || peek() != ';')
                return fail ("illegal numeric character reference");
            ++pos;
        }
        else
        {
            int digits = 0;
            while (! atEnd() && peek() != ';')
            {
                if (text[pos] < '0' || text[pos] > '9' || ++digits > 12)
                    return fail ("illegal numeric character reference");
                codePoint = codePoint * 10u + static_cast<std::uint32_t> (text[pos] - '0');
                ++pos;
            }
            if (digits == 0 || peek() != ';')
                return fail ("illegal numeric character reference");
            ++pos;
        }

        if (codePoint > 0x10ffffu || (codePoint >= 0xd800u && codePoint <= 0xdfffu))
            return fail ("illegal numeric character reference");
        appendUtf8 (out, codePoint);
        return true;
    }

    bool readQuotedString (std::string& out)
    {
        const char quote = peek();
        if (quote != '"' && quote != '\'')
            return fail ("expected a quoted attribute value");
        ++pos;

        for (;;)
        {
            if (atEnd())
                return fail ("unmatched quotes");
            const char c = text[pos];
            if (c == quote)
            {
                ++pos;
                return true;
            }
            if (c == '&')
            {
                if (! readEntity (out))
                    return false;
                continue;
            }
            out += c;
            ++pos;
        }
    }

    std::unique_ptr<XmlElement> parseElement (int depth);
};

std::unique_ptr<XmlElement> XmlParser::parseElement (int depth)
{
    if (atEnd() || peek() != '<')
    {
        fail ("expected an element");
        return nullptr;
    }
    ++pos;

    if (! isNameChar (peek()))
    {
        skipPlainWhitespace();
        if (! isNameChar (peek()))
        {
            fail ("tag name missing");
            return nullptr;
        }
    }

    const std::size_t nameStart = pos;
    while (! atEnd() && isNameChar (text[pos]))
        ++pos;
    if (pos == nameStart)
    {
        fail ("tag name missing");
        return nullptr;
    }

    auto element = std::make_unique<XmlElement> (gc::String (text.substr (nameStart, pos - nameStart)));

    bool selfClosing = false;
    for (;;)
    {
        skipPlainWhitespace();
        if (atEnd())
        {
            fail ("unexpected end of input in tag");
            return nullptr;
        }
        const char c = peek();
        if (c == '/' && peekAt (1) == '>')
        {
            pos += 2;
            selfClosing = true;
            break;
        }
        if (c == '>')
        {
            ++pos;
            break;
        }
        if (isNameChar (c))
        {
            const std::size_t attributeNameStart = pos;
            while (! atEnd() && isNameChar (text[pos]))
                ++pos;
            gc::String attributeName (text.substr (attributeNameStart, pos - attributeNameStart));

            skipPlainWhitespace();
            if (atEnd() || peek() != '=')
            {
                fail ("expected '=' after attribute name");
                return nullptr;
            }
            ++pos;
            skipPlainWhitespace();
            std::string attributeValue;
            if (! readQuotedString (attributeValue))
                return nullptr;
            element->addAttribute (std::move (attributeName), gc::String (std::move (attributeValue)));
            continue;
        }
        fail ("illegal character in tag");
        return nullptr;
    }

    if (selfClosing)
        return element;

    // The declaration has children (possibly none): the toolkit's nesting cap
    // applies here (root = depth 0).
    if (depth >= XmlDocument::kMaxElementNestingDepth)
    {
        fail ("elements nested too deeply");
        return nullptr;
    }

    for (;;)
    {
        const std::size_t preWhitespace = pos;
        skipPlainWhitespace();
        if (atEnd())
        {
            fail ("unmatched tags");
            return nullptr;
        }

        const char c = peek();
        if (c == '<')
        {
            if (startsWith ("</"))
            {
                pos += 2;
                const std::size_t closeStart = pos;
                while (! atEnd() && isNameChar (text[pos]))
                    ++pos;
                const std::string closeName = text.substr (closeStart, pos - closeStart);
                skipPlainWhitespace();
                if (atEnd() || peek() != '>')
                {
                    fail ("malformed close tag");
                    return nullptr;
                }
                ++pos;
                if (closeName != element->getTagName().toStdString())
                {
                    fail ("mismatched close tag");
                    return nullptr;
                }
                break;
            }
            if (startsWith ("<![CDATA["))
            {
                pos += 9;
                const std::size_t close = text.find ("]]>", pos);
                if (close == std::string::npos)
                {
                    fail ("unterminated CDATA section");
                    return nullptr;
                }
                element->addChildElement (
                    XmlElement::createTextElement (gc::String (text.substr (pos, close - pos))));
                pos = close + 3;
                continue;
            }
            if (startsWith ("<!--") || startsWith ("<?"))
            {
                if (! skipIgnoredElement())
                    return nullptr;
                continue;
            }
            auto child = parseElement (depth + 1);
            if (child == nullptr)
                return nullptr;
            element->addChildElement (std::move (child));
            continue;
        }

        // A character block: roll back to include the leading whitespace.
        pos = preWhitespace;
        std::string content;
        bool hasNonWhitespace = false;
        for (;;)
        {
            if (atEnd())
            {
                fail ("unmatched tags");
                return nullptr;
            }
            const char tc = peek();
            if (tc == '<')
            {
                if (startsWith ("<!--") || startsWith ("<?"))
                {
                    if (! skipIgnoredElement())
                        return nullptr;
                    continue;
                }
                break;
            }
            if (tc == '&')
            {
                std::string decoded;
                if (! readEntity (decoded))
                    return nullptr;
                for (const char dc : decoded)
                    if (! isXmlWhitespace (dc))
                        hasNonWhitespace = true;
                content += decoded;
                continue;
            }
            if (tc == '\r')
            {
                ++pos;
                if (! atEnd() && peek() == '\n')
                    ++pos;
                content += '\n';
                hasNonWhitespace = true;
                continue;
            }
            if (! isXmlWhitespace (tc))
                hasNonWhitespace = true;
            content += tc;
            ++pos;
        }

        if (hasNonWhitespace)
            element->addChildElement (XmlElement::createTextElement (gc::String (std::move (content))));
    }

    return element;
}
} // namespace

//==============================================================================
// XmlElement
//==============================================================================
XmlElement::XmlElement (gc::String tagNameIn) : tagName_ (std::move (tagNameIn)) {}

XmlElement::~XmlElement() = default;

std::unique_ptr<XmlElement> XmlElement::createTextElement (const gc::String& text)
{
    std::unique_ptr<XmlElement> element (new XmlElement (gc::String()));
    element->textNode_ = true;
    element->text_ = text;
    return element;
}

void XmlElement::addAttribute (gc::String name, gc::String value)
{
    attributes_.push_back ({ std::move (name), std::move (value) });
}

void XmlElement::addChildElement (std::unique_ptr<XmlElement> child)
{
    if (child != nullptr)
        children_.push_back (std::move (child));
}

const gc::String& XmlElement::getAttributeName (int index) const noexcept
{
    if (index < 0 || index >= getNumAttributes())
        return emptyString();
    return attributes_[static_cast<std::size_t> (index)].name;
}

const gc::String& XmlElement::getAttributeValue (int index) const noexcept
{
    if (index < 0 || index >= getNumAttributes())
        return emptyString();
    return attributes_[static_cast<std::size_t> (index)].value;
}

gc::String XmlElement::getStringAttribute (const char* name) const
{
    for (const auto& attribute : attributes_)
        if (attribute.name == name)
            return attribute.value;
    return {};
}

int XmlElement::getIntAttribute (const char* name, int defaultValue) const noexcept
{
    for (const auto& attribute : attributes_)
        if (attribute.name == name)
            return attribute.value.toInt();
    return defaultValue;
}

double XmlElement::getDoubleAttribute (const char* name, double defaultValue) const noexcept
{
    for (const auto& attribute : attributes_)
        if (attribute.name == name)
            return attribute.value.getDoubleValue();
    return defaultValue;
}

gc::String XmlElement::getAllSubText() const
{
    if (textNode_)
        return text_;

    gc::String result;
    for (const auto& child : children_)
        result += child->getAllSubText();
    return result;
}

const XmlElement* XmlElement::getChildElement (int index) const noexcept
{
    if (index < 0 || index >= getNumChildElements())
        return nullptr;
    return children_[static_cast<std::size_t> (index)].get();
}

const XmlElement* XmlElement::getChildByName (const char* tagName) const noexcept
{
    for (const auto& child : children_)
        if (! child->textNode_ && child->tagName_ == tagName)
            return child.get();
    return nullptr;
}

//==============================================================================
// XmlDocument
//==============================================================================
std::unique_ptr<XmlElement> XmlDocument::parse (const gc::String& text, gc::String& outError)
{
    outError = {};
    XmlParser parser (text.stdString());

    if (! parser.skipMisc())
    {
        outError = parser.error;
        return nullptr;
    }
    if (parser.atEnd())
    {
        outError = "not enough input";
        return nullptr;
    }
    if (parser.startsWith ("<!DOCTYPE"))
    {
        if (! parser.skipDoctype())
        {
            outError = parser.error;
            return nullptr;
        }
        if (! parser.skipMisc())
        {
            outError = parser.error;
            return nullptr;
        }
    }
    if (parser.atEnd() || parser.peek() != '<')
    {
        outError = "no root element";
        return nullptr;
    }

    auto root = parser.parseElement (0);
    if (parser.failed)
    {
        outError = parser.error;
        return nullptr;
    }
    if (root == nullptr)
    {
        outError = "no root element";
        return nullptr;
    }
    return root;
}

std::unique_ptr<XmlElement> XmlDocument::parse (const gc::String& text)
{
    gc::String error;
    return parse (text, error);
}
} // namespace gc
