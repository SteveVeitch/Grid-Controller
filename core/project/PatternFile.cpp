#include "project/PatternFile.h"

#include <initializer_list>
#include <string>

#include "Constants.h"
#include "project/AtomicFile.h"
#include "project/PatternStepOrder.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace gc::core::project
{
namespace
{
bool hasUnknownKey (const juce::DynamicObject* object,
                    const std::initializer_list<const char*>& allowed,
                    const gc::String& where,
                    gc::String& outReason)
{
    for (const auto& property : object->getProperties())
    {
        const gc::String name = fromToolkitText (property.name.toString());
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
                    gc::String& out, gc::String& outReason)
{
    const auto value = object->getProperty (name);
    if (value.isVoid())
    {
        outReason = gc::String ("missing field '") + name + "'";
        return false;
    }
    if (! value.isString())
    {
        outReason = gc::String ("field '") + name + "' is not a string";
        return false;
    }
    out = fromToolkitText (value.toString());
    return true;
}

bool parseStep (const juce::var& value, int index, PatternFileStep& out, gc::String& outReason)
{
    const auto* object = value.getDynamicObject();
    const gc::String which = gc::String ("step ") + gc::String (index);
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

    gc::String rangeReason;
    if (! isValidPatternStep (out.toPatternStep (0), rangeReason))
    {
        outReason = which + ": " + rangeReason;
        return false;
    }
    return true;
}
} // namespace

bool PatternFile::isValidPatternFileName (const gc::String& name, gc::String& outReason)
{
    outReason.clear();
    if (name.isEmpty())
    {
        outReason = "the pattern name is empty (use 1 to " + gc::String (gc::core::kMaxPatternFileNameChars)
                    + " characters: letters, digits, '-' or '_')";
        return false;
    }
    if (name.length() > gc::core::kMaxPatternFileNameChars)
    {
        outReason = "the pattern name is longer than "
                    + gc::String (gc::core::kMaxPatternFileNameChars) + " characters";
        return false;
    }
    for (const auto ch : name)
    {
        const auto c = (char32_t) ch;
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                             || c == '-' || c == '_';
        if (! allowed)
        {
            outReason = "the pattern name contains '" + gc::String::charToString (c)
                        + "' (only letters, digits, '-' and '_' are allowed)";
            return false;
        }
    }
    return true;
}

bool PatternFile::validatePatternFileData (const PatternFileData& data, gc::String& outReason)
{
    outReason.clear();
    if (! isValidPatternFileName (data.name, outReason))
    {
        outReason = "field 'name' is not valid: " + outReason;
        return false;
    }
    if (data.length < gc::core::kMinPatternLength || data.length > gc::core::kMaxPatternLength)
    {
        outReason = gc::String ("field 'length' ") + gc::String (data.length) + " is outside "
                    + gc::String (gc::core::kMinPatternLength) + ".."
                    + gc::String (gc::core::kMaxPatternLength);
        return false;
    }
    if (data.swing < gc::core::kMinSwingPercent || data.swing > gc::core::kMaxSwingPercent)
    {
        outReason = gc::String ("field 'swing' ") + gc::String (data.swing) + " is outside "
                    + gc::String (gc::core::kMinSwingPercent) + ".."
                    + gc::String (gc::core::kMaxSwingPercent);
        return false;
    }
    for (int i = 0; i < 16; ++i)
    {
        const auto& role = data.padRoles[i];
        if (role.length() > gc::core::kMaxPatternFilePadRoleChars)
        {
            outReason = gc::String ("pad_roles entry ") + gc::String (i) + " is too long";
            return false;
        }
        for (const auto ch : role)
            if ((char32_t) ch > 0x7F)
            {
                outReason = gc::String ("pad_roles entry ") + gc::String (i) + " contains a non-ASCII byte";
                return false;
            }
    }
    if (data.steps.size() > (std::size_t) gc::core::kMaxPatternSteps)
    {
        outReason = gc::String ("the pattern carries ") + gc::String ((int) data.steps.size())
                    + " step records (the budget is " + gc::String ((int) gc::core::kMaxPatternSteps) + ")";
        return false;
    }
    for (std::size_t i = 0; i < data.steps.size(); ++i)
    {
        const auto& step = data.steps[i];
        gc::String rangeReason;
        if (! isValidPatternStep (step.toPatternStep (0), rangeReason))
        {
            outReason = gc::String ("step ") + gc::String ((int) i) + ": " + rangeReason;
            return false;
        }
        for (std::size_t prior = 0; prior < i; ++prior)
            if (data.steps[prior].pad == step.pad && data.steps[prior].step == step.step
                && data.steps[prior].note == step.note)
            {
                outReason = gc::String ("duplicate (pad, step, note) ") + gc::String (step.pad) + "/"
                            + gc::String (step.step) + "/" + gc::String (step.note) + " at step "
                            + gc::String ((int) i);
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

gc::String PatternFile::serialisePatternFile (const PatternFileData& data)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("format", kFormatName);
    object->setProperty ("format_version", gc::core::kPatternFileFormatVersion);
    object->setProperty ("name", toolkitText (data.name));
    object->setProperty ("length", data.length);
    object->setProperty ("swing", data.swing);

    juce::Array<juce::var> roles;
    for (int i = 0; i < 16; ++i)
        roles.add (toolkitText (data.padRoles[i]));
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

    return fromToolkitText (juce::JSON::toString (juce::var (object), false));
}

bool PatternFile::parsePatternFile (const gc::String& text,
                                    PatternFileData& out,
                                    gc::String& outReason)
{
    const std::string raw = text.toStdString();
    if (raw.size() > gc::core::kMaxPatternFileBytes)
    {
        outReason = gc::String ("the pattern file is ") + gc::String ((std::int64_t) raw.size())
                        + " bytes, above the " + gc::String ((std::int64_t) gc::core::kMaxPatternFileBytes)
                        + "-byte cap";
        return false;
    }
    for (const unsigned char c : raw)
        if (c > 0x7F)
        {
            outReason = "the pattern file contains a non-ASCII byte (ASCII JSON only)";
            return false;
        }

    const juce::var parsed = juce::JSON::parse (toolkitText (text));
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

    gc::String format;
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
        outReason = gc::String ("field 'format_version' is ") + gc::String (version)
                        + ", not the supported " + gc::String (gc::core::kPatternFileFormatVersion);
        return false;
    }

    PatternFileData data;
    if (! requireString (object, "name", data.name, outReason))
        return false;
    gc::String nameReason;
    if (! isValidPatternFileName (data.name, nameReason))
    {
        outReason = "field 'name': " + nameReason;
        return false;
    }

    if (! detail::requireInt (object, "length", data.length, outReason))
        return false;
    if (data.length < gc::core::kMinPatternLength || data.length > gc::core::kMaxPatternLength)
    {
        outReason = gc::String ("field 'length' ") + gc::String (data.length)
                        + " is outside " + gc::String (gc::core::kMinPatternLength)
                        + ".." + gc::String (gc::core::kMaxPatternLength);
        return false;
    }

    if (! detail::requireInt (object, "swing", data.swing, outReason))
        return false;
    if (data.swing < gc::core::kMinSwingPercent || data.swing > gc::core::kMaxSwingPercent)
    {
        outReason = gc::String ("field 'swing' ") + gc::String (data.swing)
                        + " is outside " + gc::String (gc::core::kMinSwingPercent)
                        + ".." + gc::String (gc::core::kMaxSwingPercent);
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
            outReason = gc::String ("pad_roles entry ") + gc::String (i) + " is not a string";
            return false;
        }
        data.padRoles[i] = fromToolkitText (roleVar.toString());
        if (data.padRoles[i].length() > gc::core::kMaxPatternFilePadRoleChars)
        {
            outReason = gc::String ("pad_roles entry ") + gc::String (i) + " is "
                            + gc::String (data.padRoles[i].length()) + " characters, above "
                            + gc::String (gc::core::kMaxPatternFilePadRoleChars);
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
        outReason = gc::String ("field 'steps' carries ") + gc::String (stepsArray->size())
                    + " records, above the " + gc::String ((int) gc::core::kMaxPatternSteps)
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
                outReason = gc::String ("duplicate (pad, step, note) ")
                                + gc::String (step.pad) + "/" + gc::String (step.step)
                                + "/" + gc::String (step.note) + " at step " + gc::String (i);
                return false;
            }
        data.steps.push_back (step);
    }

    out = std::move (data);
    return true;
}

io::PortStatus PatternFile::writePatternFile (io::IFileAccessPort& fs,
                                              const gc::String& logicalPath,
                                              const PatternFileData& data)
{
    gc::String dataReason;
    if (! validatePatternFileData (data, dataReason))
        return io::PortStatus::failure ("pattern file refused: " + dataReason);
    const gc::String text = serialisePatternFile (data);
    const std::size_t bytes = (std::size_t) text.getNumBytesAsUTF8();
    if (bytes > gc::core::kMaxPatternFileBytes)
        return io::PortStatus::failure ("pattern file '" + logicalPath + "' is "
                                        + gc::String ((std::int64_t) bytes) + " bytes, above the "
                                        + gc::String ((std::int64_t) gc::core::kMaxPatternFileBytes) + "-byte cap");
    if (auto status = writeAtomically (fs, logicalPath, text); ! status.ok)
        return io::PortStatus::failure ("pattern file write to '" + logicalPath + "': " + status.reason);
    return io::PortStatus::success();
}

io::PortStatus PatternFile::readPatternFile (io::IFileAccessPort& fs,
                                             const gc::String& logicalPath,
                                             PatternFileData& out,
                                             gc::String& outReason)
{
    gc::String text;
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
