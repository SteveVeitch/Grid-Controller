// Story 43 (Epic 3): the project's own tagged value type and dynamic object,
// replacing the toolkit's var for the core's persisted records, JSON trees and
// undo commands. No toolkit headers. Behaviour is pinned by the story-40 JSON
// fixtures and the tests in tests/BaseTests.cpp.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/Array.h"
#include "base/String.h"

namespace gc
{
class var;
class DynamicObject;

// A tagged union: void, bool, int64, String, Array<var> and DynamicObject.
// Integers are the only numeric tag (the project format persists integers
// only; a floating-point value cannot even be constructed). Copies are
// shallow - arrays and objects are shared, clone() is the deep copy.
class var
{
public:
    enum class Type
    {
        Void,
        Bool,
        Int,
        String,
        Array,
        Object
    };

    var() = default;

    template <typename T, std::enable_if_t<std::is_same_v<std::decay_t<T>, bool>, int> = 0>
    var (T value) : type_ (Type::Bool), bool_ (value) {}

    template <typename T,
              std::enable_if_t<std::is_integral_v<T> && ! std::is_same_v<std::decay_t<T>, bool>
                                   && ! std::is_same_v<std::decay_t<T>, char>
                                   && ! std::is_same_v<std::decay_t<T>, wchar_t>
                                   && ! std::is_same_v<std::decay_t<T>, char16_t>
                                   && ! std::is_same_v<std::decay_t<T>, char32_t>,
                               long> = 0>
    var (T value) : type_ (Type::Int), int_ (static_cast<std::int64_t> (value)) {}

    var (const char* text);

    // A deduced gc::String only: a plain non-template String constructor
    // would let double convert through String(double) into a string var.
    template <typename T, std::enable_if_t<std::is_same_v<std::decay_t<T>, gc::String>, int> = 0>
    var (T&& text) : type_ (Type::String), string_ (std::forward<T> (text)) {}

    var (const gc::Array<var>& items);
    var (gc::Array<var>&& items);
    var (DynamicObject* object);

    var (const var& other);
    var (var&& other) noexcept;
    var& operator= (const var& other);
    var& operator= (var&& other) noexcept;

    // --- predicates ------------------------------------------------------
    Type getType() const noexcept { return type_; }
    bool isVoid() const noexcept { return type_ == Type::Void; }
    bool isBool() const noexcept { return type_ == Type::Bool; }
    // One integer tag: both predicates are true for an integer value (the
    // toolkit reported these half-and-half; the persisted rule is "integers").
    bool isInt() const noexcept { return type_ == Type::Int; }
    bool isInt64() const noexcept { return type_ == Type::Int; }
    bool isString() const noexcept { return type_ == Type::String; }
    bool isArray() const noexcept { return type_ == Type::Array; }
    bool isObject() const noexcept { return type_ == Type::Object; }

    // --- accessors -------------------------------------------------------
    std::int64_t toInt64() const;
    int toInt() const;
    bool toBool() const;
    gc::String toString() const;

    // Exactly one arithmetic conversion, so (int) v and (long long) v compile
    // unambiguously on LP64 targets.
    operator std::int64_t() const { return toInt64(); }

    gc::Array<var>* getArray() const noexcept { return array_.get(); }
    DynamicObject* getDynamicObject() const noexcept;

    // Object property read: returns a reference to a shared void var when the
    // value is not an object or the key is absent.
    const var& operator[] (const char* name) const;
    var getProperty (const char* name, const var& defaultValue) const;
    bool hasProperty (const char* name) const;

    // Deep copy (arrays and objects are cloned recursively).
    var clone() const;

    bool equals (const var& other) const;

private:
    Type type_ = Type::Void;
    bool bool_ = false;
    std::int64_t int_ = 0;
    gc::String string_;
    std::shared_ptr<gc::Array<var>> array_;
    std::shared_ptr<DynamicObject> object_;
};

// Insertion-ordered property bag. One var owns a DynamicObject through a
// shared pointer; copies of the var share it (the toolkit's value semantics).
class DynamicObject : public std::enable_shared_from_this<DynamicObject>
{
public:
    using Ptr = std::shared_ptr<DynamicObject>;

    struct Property
    {
        gc::String name;
        var value;
    };

    DynamicObject() = default;
    ~DynamicObject();

    const var& getProperty (const char* name) const;
    const var& getProperty (const gc::String& name) const;
    var getProperty (const char* name, const var& defaultValue) const;

    void setProperty (const char* name, const var& newValue);
    void setProperty (const gc::String& name, const var& newValue);
    bool hasProperty (const char* name) const;
    void removeProperty (const char* name);
    void clear();

    const std::vector<Property>& getProperties() const noexcept { return properties_; }

    Ptr clone() const;
    bool equals (const DynamicObject& other) const;

private:
    std::vector<Property> properties_;
};

inline DynamicObject* var::getDynamicObject() const noexcept
{
    return object_.get();
}

bool operator== (const var& a, const var& b);
bool operator!= (const var& a, const var& b);
bool operator== (const var& a, const char* b);
bool operator!= (const var& a, const char* b);
bool operator== (const var& a, const gc::String& b);
bool operator!= (const var& a, const gc::String& b);
} // namespace gc
