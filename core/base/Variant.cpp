// Story 43 (Epic 3): gc::var / gc::DynamicObject implementation.
#include "base/Variant.h"

#include <utility>

namespace gc
{
namespace
{
const var& nullVar()
{
    static const var value;
    return value;
}
} // namespace

//==============================================================================
// DynamicObject
//==============================================================================
DynamicObject::~DynamicObject() = default;

const var& DynamicObject::getProperty (const char* name) const
{
    for (const auto& property : properties_)
        if (property.name == name)
            return property.value;
    return nullVar();
}

const var& DynamicObject::getProperty (const gc::String& name) const
{
    for (const auto& property : properties_)
        if (property.name == name)
            return property.value;
    return nullVar();
}

var DynamicObject::getProperty (const char* name, const var& defaultValue) const
{
    for (const auto& property : properties_)
        if (property.name == name)
            return property.value;
    return defaultValue;
}

void DynamicObject::setProperty (const char* name, const var& newValue)
{
    setProperty (gc::String (name), newValue);
}

void DynamicObject::setProperty (const gc::String& name, const var& newValue)
{
    for (auto& property : properties_)
    {
        if (property.name == name)
        {
            property.value = newValue;
            return;
        }
    }
    properties_.push_back ({ name, newValue });
}

bool DynamicObject::hasProperty (const char* name) const
{
    for (const auto& property : properties_)
        if (property.name == name)
            return true;
    return false;
}

void DynamicObject::removeProperty (const char* name)
{
    properties_.erase (std::remove_if (properties_.begin(), properties_.end(),
                                       [name] (const Property& property) { return property.name == name; }),
                       properties_.end());
}

void DynamicObject::clear()
{
    properties_.clear();
}

DynamicObject::Ptr DynamicObject::clone() const
{
    auto copy = std::make_shared<DynamicObject>();
    copy->properties_.reserve (properties_.size());
    for (const auto& property : properties_)
        copy->properties_.push_back ({ property.name, property.value.clone() });
    return copy;
}

bool DynamicObject::equals (const DynamicObject& other) const
{
    if (properties_.size() != other.properties_.size())
        return false;
    for (const auto& property : properties_)
    {
        bool found = false;
        for (const auto& otherProperty : other.properties_)
        {
            if (otherProperty.name == property.name)
            {
                if (! property.value.equals (otherProperty.value))
                    return false;
                found = true;
                break;
            }
        }
        if (! found)
            return false;
    }
    return true;
}

//==============================================================================
// var
//==============================================================================
var::var (const char* text) : type_ (Type::String), string_ (text != nullptr ? text : "") {}

var::var (const gc::Array<var>& items)
    : type_ (Type::Array), array_ (std::make_shared<gc::Array<var>> (items))
{
}

var::var (gc::Array<var>&& items)
    : type_ (Type::Array), array_ (std::make_shared<gc::Array<var>> (std::move (items)))
{
}

var::var (DynamicObject* object)
{
    if (object != nullptr)
    {
        type_ = Type::Object;
        object_ = std::shared_ptr<DynamicObject> (object);
    }
}

var::var (const var& other) = default;
var::var (var&& other) noexcept = default;
var& var::operator= (const var& other) = default;
var& var::operator= (var&& other) noexcept = default;

std::int64_t var::toInt64() const
{
    switch (type_)
    {
        case Type::Bool:   return bool_ ? 1 : 0;
        case Type::Int:    return int_;
        case Type::String: return string_.toInt64();
        default:           return 0;
    }
}

int var::toInt() const
{
    return static_cast<int> (toInt64());
}

bool var::toBool() const
{
    switch (type_)
    {
        case Type::Bool:   return bool_;
        case Type::Int:    return int_ != 0;
        case Type::String: return string_.isNotEmpty();
        case Type::Array:  return array_ != nullptr && array_->size() > 0;
        case Type::Object: return object_ != nullptr;
        default:           return false;
    }
}

gc::String var::toString() const
{
    switch (type_)
    {
        case Type::Void:   return gc::String();
        case Type::Bool:   return gc::String (bool_ ? "1" : "0");
        case Type::Int:    return gc::String (int_);
        case Type::String: return string_;
        case Type::Array:  return gc::String ("[Array]");
        case Type::Object: return gc::String ("Object");
    }
    return gc::String();
}

const var& var::operator[] (const char* name) const
{
    if (auto* object = getDynamicObject())
        return object->getProperty (name);
    return nullVar();
}

var var::getProperty (const char* name, const var& defaultValue) const
{
    if (auto* object = getDynamicObject())
        return object->getProperty (name, defaultValue);
    return defaultValue;
}

bool var::hasProperty (const char* name) const
{
    return getDynamicObject() != nullptr && getDynamicObject()->hasProperty (name);
}

var var::clone() const
{
    switch (type_)
    {
        case Type::Void:
        case Type::Bool:
        case Type::Int:
        case Type::String:
            return *this;

        case Type::Array:
        {
            var result;
            result.type_ = Type::Array;
            result.array_ = std::make_shared<gc::Array<var>>();
            if (array_ != nullptr)
                for (const auto& item : *array_)
                    result.array_->add (item.clone());
            return result;
        }

        case Type::Object:
        {
            var result;
            if (object_ != nullptr)
            {
                result.type_ = Type::Object;
                result.object_ = object_->clone();
            }
            return result;
        }
    }
    return {};
}

bool var::equals (const var& other) const
{
    if (type_ != other.type_)
        return false;

    switch (type_)
    {
        case Type::Void:   return true;
        case Type::Bool:   return bool_ == other.bool_;
        case Type::Int:    return int_ == other.int_;
        case Type::String: return string_ == other.string_;

        case Type::Array:
        {
            if (array_.get() == other.array_.get())
                return true;
            if (array_ == nullptr || other.array_ == nullptr)
                return false;
            if (array_->size() != other.array_->size())
                return false;
            for (int i = 0; i < array_->size(); ++i)
                if (! (*array_)[i].equals ((*other.array_)[i]))
                    return false;
            return true;
        }

        case Type::Object:
        {
            if (object_.get() == other.object_.get())
                return true;
            if (object_ == nullptr || other.object_ == nullptr)
                return false;
            return object_->equals (*other.object_);
        }
    }
    return false;
}

bool operator== (const var& a, const var& b)
{
    return a.equals (b);
}

bool operator!= (const var& a, const var& b)
{
    return ! a.equals (b);
}

bool operator== (const var& a, const char* b)
{
    return a.toString() == b;
}

bool operator!= (const var& a, const char* b)
{
    return ! (a == b);
}

bool operator== (const var& a, const gc::String& b)
{
    return a.toString() == b;
}

bool operator!= (const var& a, const gc::String& b)
{
    return ! (a == b);
}
} // namespace gc
