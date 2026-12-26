#include "project/PatternFile.h"

#include <initializer_list>
#include <string>

#include "Constants.h"
#include "project/AtomicFile.h"
#include "project/PatternStepOrder.h"

namespace gc::core::project
{
namespace
{
bool hasUnknownKey (const juce::DynamicObject* object,
                    const std::initializer_list<const char*>& allowed,
                    const juce::String& where,
                    juce::String& outReason)
{
    for (const auto& property : object->getProperties())
    {
        const juce::String name = property.name.toString();
        bool known = false;
        for (const auto* candidate : allowed)
            if (name == candidate)
            {
                known = true;
                break;
            }
        if (! known)
        {
            outReason = "unknown key '" + name + "' in " + where;
            return true;
        }
    }
    return false;
}

bool requireString (const juce::DynamicObject* object, const char* name,
                    juce::String& out, juce::String& outReason)
{
    const auto value = object->getProperty (name);
    if (value.isVoid())
    {
        outReason = juce::String ("missing field '") + name + "'";
        return false;
    }
    if (! value.isString())
    {
        outReason = juce::String ("field '") + name + "' is not a string";
        return false;
    }
    out = value.toString();
    return true;
}

bool parseStep (const juce::var& value, int index, PatternFileStep& out, juce::String& outReason)
{
    const auto* object = value.getDynamicObject();
    const juce::String which = juce::String ("step ") + juce::String (index);
    if (object == nullptr)
    {
        outReason = which + " is not a JSON object";
        return false;
    }
    if (hasUnknownKey (object, { "pad", "step", "note", "velocity", "offset",
                                 "probability", "ratchet", "length", "on" },
                       which, outReason))
        return false;

    if (! detail::requireInt (object, "pad", out.pad, outReason)
        || ! detail::requireInt (object, "step", out.step, outReason)
        || ! detail::requireInt (object, "note", out.note, outReason)
        || ! detail::requireInt (object, "velocity", out.velocity, outReason)
        || ! detail::requireInt (object, "offset", out.offset, outReason)
        || ! detail::requireInt (object, "probability", out.probability, outReason)
        || ! detail::requireInt (object, "ratchet", out.ratchet, outReason)
        || ! detail::requireInt (object, "length", out.length, outReason)
        || ! detail::requireInt (object, "on", out.on, outReason))
    {
        outReason = which + ": " + outReason;
        return false;
    }

    juce::String rangeReason;
    if (! isValidPatternStep (out.toPatternStep (0), rangeReason))
    {
        outReason = which + ": " + rangeReason;
        return false;
    }
    return true;
}
} // namespace

bool PatternFile::isValidPatternFileName (const juce::String& name, juce::String& outReason)
{
    outReason.clear();
    if (name.isEmpty())
    {
        outReason = "the pattern name is empty (use 1 to " + juce::String (gc::core::kMaxPatternFileNameChars)
                    + " characters: letters, digits, '-' or '_')";
        return false;
    }
    if (name.length() > gc::core::kMaxPatternFileNameChars)
    {
        outReason = "the pattern name is longer than "
                    + juce::String (gc::core::kMaxPatternFileNameChars) + " characters";
        return false;
    }
    for (const auto ch : name)
    {
        const auto c = (juce::juce_wchar) ch;
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                             || c == '-' || c == '_';
        if (! allowed)
        {
            outReason = "the pattern name contains '" + juce::String::charToString (c)
                        + "' (only letters, digits, '-' and '_' are allowed)";
            return false;
        }
    }
    return true;
}

bool PatternFile::validatePatternFileData (const PatternFileData& data, juce::String& outReason)
{
    outReason.clear();
    if (! isValidPatternFileName (data.name, outReason))
    {
        outReason = "field 'name' is not valid: " + outReason;
        return false;
    }
    if (data.length < gc::core::kMinPatternLength || data.length > gc::core::kMaxPatternLength)
    {
        outReason = juce::String ("field 'length' ") + juce::String (data.length) + " is outside "
                    + juce::String (gc::core::kMinPatternLength) + ".."
                    + juce::String (gc::core::kMaxPatternLength);
        return false;
    }
    if (data.swing < gc::core::kMinSwingPercent || data.swing > gc::core::kMaxSwingPercent)
    {
        outReason = juce::String ("field 'swing' ") + juce::String (data.swing) + " is outside "
                    + juce::String (gc::core::kMinSwingPercent) + ".."
                    + juce::String (gc::core::kMaxSwingPercent);
        return false;
    }
    for (int i = 0; i < 16; ++i)
    {
        const auto& role = data.padRoles[i];
        if (role.length() > gc::core::kMaxPatternFilePadRoleChars)
        {
            outReason = juce::String ("pad_roles entry ") + juce::String (i) + " is too long";
            return false;
        }
        for (const auto ch : role)
            if ((juce::juce_wchar) ch > 0x7F)
            {
                outReason = juce::String ("pad_roles entry ") + juce::String (i) + " contains a non-ASCII byte";
                return false;
            }
    }
    if (data.steps.size() > (std::size_t) gc::core::kMaxPatternSteps)
    {
        outReason = juce::String ("the pattern carries ") + juce::String ((int) data.steps.size())
                    + " step records (the budget is " + juce::String ((int) gc::core::kMaxPatternSteps) + ")";
        return false;
    }
    for (std::size_t i = 0; i < data.steps.size(); ++i)
    {
        const auto& step = data.steps[i];
        juce::String rangeReason;
        if (! isValidPatternStep (step.toPatternStep (0), rangeReason))
        {
            outReason = juce::String ("step ") + juce::String ((int) i) + ": " + rangeReason;
            return false;
        }
        for (std::size_t prior = 0; prior < i; ++prior)
            if (data.steps[prior].pad == step.pad && data.steps[prior].step == step.step
                && data.steps[prior].note == step.note)
            {
                outReason = juce::String ("duplicate (pad, step, note) ") + juce::String (step.pad) + "/"
                            + juce::String (step.step) + "/" + juce::String (step.note) + " at step "
                            + juce::String ((int) i);
                return false;
            }
    }
    return true;
}

PatternStep PatternFileStep::toPatternStep (int bank) const
{
    PatternStep out;
    out.bank = bank;
    out.pad = pad;
    out.step = step;
    out.on = on;
    out.velocity = velocity;
    out.probability = probability;
    out.ratchet = ratchet;
    out.length = length;
    out.offset = offset;
    out.note = note;
    return out;
}

juce::String PatternFile::serialisePatternFile (const PatternFileData& data)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("format", kFormatName);
    object->setProperty ("format_version", gc::core::kPatternFileFormatVersion);
    object->setProperty ("name", data.name);
    object->setProperty ("length", data.length);
    object->setProperty ("swing", data.swing);

    juce::Array<juce::var> roles;
    for (int i = 0; i < 16; ++i)
        roles.add (data.padRoles[i]);
    object->setProperty ("pad_roles", roles);

    juce::Array<juce::var> steps;
    for (const auto& step : data.steps)
    {
        auto* stepObject = new juce::DynamicObject();
        stepObject->setProperty ("pad", step.pad);
        stepObject->setProperty ("step", step.step);
        stepObject->setProperty ("note", step.note);
        stepObject->setProperty ("velocity", step.velocity);
        stepObject->setProperty ("offset", (std::int64_t) step.offset);
        stepObject->setProperty ("probability", step.probability);
        stepObject->setProperty ("ratchet", step.ratchet);
        stepObject->setProperty ("length", step.length);
        stepObject->setProperty ("on", step.on);
        steps.add (juce::var (stepObject));
    }
    object->setProperty ("steps", steps);

    return juce::JSON::toString (juce::var (object), false);
}

bool PatternFile::parsePatternFile (const juce::String& text,
                                    PatternFileData& out,
                                    juce::String& outReason)
{
    const std::string raw = text.toStdString();
    if (raw.size() > gc::core::kMaxPatternFileBytes)
    {
        outReason = juce::String ("the pattern file is ") + juce::String ((std::int64_t) raw.size())
                        + " bytes, above the " + juce::String ((std::int64_t) gc::core::kMaxPatternFileBytes)
                        + "-byte cap";
        return false;
    }
    for (const unsigned char c : raw)
        if (c > 0x7F)
        {
            outReason = "the pattern file contains a non-ASCII byte (ASCII JSON only)";
            return false;
        }

    const juce::var parsed = juce::JSON::parse (text);
    const auto* object = parsed.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "the pattern file is not a JSON object";
        return false;
    }
    if (hasUnknownKey (object, { "format", "format_version", "name", "length",
                                 "swing", "pad_roles", "steps" },
                       "the pattern file", outReason))
        return false;

    juce::String format;
    if (! requireString (object, "format", format, outReason))
        return false;
    if (format != kFormatName)
    {
        outReason = "field 'format' is '" + format + "', not '" + kFormatName + "'";
        return false;
    }

    int version = 0;
    if (! detail::requireInt (object, "format_version", version, outReason))
        return false;
    if (version != gc::core::kPatternFileFormatVersion)
    {
        outReason = juce::String ("field 'format_version' is ") + juce::String (version)
                        + ", not the supported " + juce::String (gc::core::kPatternFileFormatVersion);
        return false;
    }

    PatternFileData data;
    if (! requireString (object, "name", data.name, outReason))
        return false;
    juce::String nameReason;
    if (! isValidPatternFileName (data.name, nameReason))
    {
        outReason = "field 'name': " + nameReason;
        return false;
    }

    if (! detail::requireInt (object, "length", data.length, outReason))
        return false;
    if (data.length < gc::core::kMinPatternLength || data.length > gc::core::kMaxPatternLength)
    {
        outReason = juce::String ("field 'length' ") + juce::String (data.length)
                        + " is outside " + juce::String (gc::core::kMinPatternLength)
                        + ".." + juce::String (gc::core::kMaxPatternLength);
        return false;
    }

    if (! detail::requireInt (object, "swing", data.swing, outReason))
        return false;
    if (data.swing < gc::core::kMinSwingPercent || data.swing > gc::core::kMaxSwingPercent)
    {
        outReason = juce::String ("field 'swing' ") + juce::String (data.swing)
                        + " is outside " + juce::String (gc::core::kMinSwingPercent)
                        + ".." + juce::String (gc::core::kMaxSwingPercent);
        return false;
    }

    const auto rolesVar = object->getProperty ("pad_roles");
    if (rolesVar.isVoid())
    {
        outReason = "missing field 'pad_roles'";
        return false;
    }
    if (! rolesVar.isArray() || rolesVar.getArray()->size() != 16)
    {
        outReason = "field 'pad_roles' is not a 16-string array";
        return false;
    }
    for (int i = 0; i < 16; ++i)
    {
        const auto& roleVar = (*rolesVar.getArray())[i];
        if (! roleVar.isString())
        {
            outReason = juce::String ("pad_roles entry ") + juce::String (i) + " is not a string";
            return false;
        }
        data.padRoles[i] = roleVar.toString();
        if (data.padRoles[i].length() > gc::core::kMaxPatternFilePadRoleChars)
        {
            outReason = juce::String ("pad_roles entry ") + juce::String (i) + " is "
                            + juce::String (data.padRoles[i].length()) + " characters, above "
                            + juce::String (gc::core::kMaxPatternFilePadRoleChars);
            return false;
        }
    }

    const auto stepsVar = object->getProperty ("steps");
    if (stepsVar.isVoid())
    {
        outReason = "missing field 'steps'";
        return false;
    }
    if (! stepsVar.isArray())
    {
        outReason = "field 'steps' is not an array";
        return false;
    }
    const auto* stepsArray = stepsVar.getArray();
    if (stepsArray->size() > (int) gc::core::kMaxPatternSteps)
    {
        outReason = juce::String ("field 'steps' carries ") + juce::String (stepsArray->size())
                    + " records, above the " + juce::String ((int) gc::core::kMaxPatternSteps)
                    + "-record budget";
        return false;
    }
    data.steps.clear();
    data.steps.reserve ((std::size_t) stepsArray->size());
    for (int i = 0; i < stepsArray->size(); ++i)
    {
        PatternFileStep step;
        if (! parseStep ((*stepsArray)[i], i, step, outReason))
            return false;
        for (const auto& prior : data.steps)
            if (prior.pad == step.pad && prior.step == step.step && prior.note == step.note)
            {
                outReason = juce::String ("duplicate (pad, step, note) ")
                                + juce::String (step.pad) + "/" + juce::String (step.step)
                                + "/" + juce::String (step.note) + " at step " + juce::String (i);
                return false;
            }
        data.steps.push_back (step);
    }

    out = std::move (data);
    return true;
}

io::PortStatus PatternFile::writePatternFile (io::IFileAccessPort& fs,
                                              const juce::String& logicalPath,
                                              const PatternFileData& data)
{
    juce::String dataReason;
    if (! validatePatternFileData (data, dataReason))
        return io::PortStatus::failure ("pattern file refused: " + dataReason);
    const juce::String text = serialisePatternFile (data);
    const std::size_t bytes = (std::size_t) text.getNumBytesAsUTF8();
    if (bytes > gc::core::kMaxPatternFileBytes)
        return io::PortStatus::failure ("pattern file '" + logicalPath + "' is "
                                        + juce::String ((std::int64_t) bytes) + " bytes, above the "
                                        + juce::String ((std::int64_t) gc::core::kMaxPatternFileBytes) + "-byte cap");
    if (auto status = writeAtomically (fs, logicalPath, text); ! status.ok)
        return io::PortStatus::failure ("pattern file write to '" + logicalPath + "': " + status.reason);
    return io::PortStatus::success();
}

io::PortStatus PatternFile::readPatternFile (io::IFileAccessPort& fs,
                                             const juce::String& logicalPath,
                                             PatternFileData& out,
                                             juce::String& outReason)
{
    juce::String text;
    if (auto status = readAllUtf8 (fs, logicalPath, text, gc::core::kMaxPatternFileBytes); ! status.ok)
    {
        outReason = "pattern file read from '" + logicalPath + "': " + status.reason;
        return io::PortStatus::failure (outReason);
    }
    if (! parsePatternFile (text, out, outReason))
    {
        outReason = "pattern file '" + logicalPath + "': " + outReason;
        return io::PortStatus::failure (outReason);
    }
    return io::PortStatus::success();
}
} // namespace gc::core::project
