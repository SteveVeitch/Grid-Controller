// Story 43 (Epic 3): the project's own bounded XML parser, replacing the
// toolkit's XML reader for the kit-pack program/manifest files. Elements,
// attributes, text nodes, the five built-in entities and CDATA only; no DTD
// processing and no external entities.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "base/String.h"

namespace gc
{
class XmlElement
{
public:
    class ChildIterator
    {
    public:
        using BaseIterator = std::vector<std::unique_ptr<XmlElement>>::const_iterator;

        ChildIterator() = default;
        explicit ChildIterator (BaseIterator iterator) : iterator_ (iterator) {}

        const XmlElement* operator*() const { return iterator_->get(); }
        ChildIterator& operator++()
        {
            ++iterator_;
            return *this;
        }
        bool operator== (const ChildIterator& other) const { return iterator_ == other.iterator_; }
        bool operator!= (const ChildIterator& other) const { return iterator_ != other.iterator_; }

    private:
        BaseIterator iterator_ {};
    };

    class ChildRange
    {
    public:
        ChildRange (ChildIterator beginIn, ChildIterator endIn) : begin_ (beginIn), end_ (endIn) {}
        ChildIterator begin() const { return begin_; }
        ChildIterator end() const { return end_; }

    private:
        ChildIterator begin_;
        ChildIterator end_;
    };

    explicit XmlElement (gc::String tagNameIn);
    ~XmlElement();

    static std::unique_ptr<XmlElement> createTextElement (const gc::String& text);

    void addAttribute (gc::String name, gc::String value);
    void addChildElement (std::unique_ptr<XmlElement> child);

    bool isTextElement() const noexcept { return textNode_; }
    const gc::String& getTagName() const noexcept { return tagName_; }

    int getNumAttributes() const noexcept { return static_cast<int> (attributes_.size()); }
    const gc::String& getAttributeName (int index) const noexcept;
    const gc::String& getAttributeValue (int index) const noexcept;

    gc::String getStringAttribute (const char* name) const;
    int getIntAttribute (const char* name, int defaultValue = 0) const noexcept;
    double getDoubleAttribute (const char* name, double defaultValue = 0.0) const noexcept;

    const gc::String& getText() const noexcept { return text_; }
    gc::String getAllSubText() const;

    int getNumChildElements() const noexcept { return static_cast<int> (children_.size()); }
    const XmlElement* getChildElement (int index) const noexcept;
    const XmlElement* getChildByName (const char* tagName) const noexcept;

    ChildRange getChildIterator() const noexcept
    {
        return ChildRange (ChildIterator (children_.begin()), ChildIterator (children_.end()));
    }

private:
    struct Attribute
    {
        gc::String name;
        gc::String value;
    };

    gc::String tagName_;
    gc::String text_;
    bool textNode_ = false;
    std::vector<Attribute> attributes_;
    std::vector<std::unique_ptr<XmlElement>> children_;
};

class XmlDocument
{
public:
    static constexpr int kMaxElementNestingDepth = 256;

    // Returns nullptr on any malformed input; the out-error overload carries a
    // short ASCII description. The root element is returned; content after it
    // is ignored (the toolkit's document tolerance).
    static std::unique_ptr<XmlElement> parse (const gc::String& text);
    static std::unique_ptr<XmlElement> parse (const gc::String& text, gc::String& outError);
};
} // namespace gc
