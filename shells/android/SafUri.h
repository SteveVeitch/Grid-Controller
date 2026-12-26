// Story 49 (Epic 3 P4, D49-c): the toolkit-free document handle that replaces
// the old toolkit URL on the SAF adapters' bind signatures. Pure value types
// (no JNI) so the Windows gate can compile and test them.
#pragma once

#include "base/String.h"

namespace gc::shell::android
{
enum class SafUriKind
{
    none,
    file,
    document,
    tree
};

struct SafUri final
{
    SafUriKind kind = SafUriKind::none;
    gc::String text;        // absolute path for `file`; the content URI otherwise
    gc::String treeText;    // the tree URI for documents derived from a picked tree

    [[nodiscard]] bool isValid() const noexcept
    {
        return kind != SafUriKind::none && text.isNotEmpty();
    }

    static SafUri file (const gc::String& absolutePath)
    {
        SafUri out;
        if (absolutePath.isNotEmpty())
        {
            out.kind = SafUriKind::file;
            out.text = absolutePath;
        }
        return out;
    }

    static SafUri document (const gc::String& uriString)
    {
        SafUri out;
        if (uriString.isNotEmpty())
        {
            out.kind = SafUriKind::document;
            out.text = uriString;
        }
        return out;
    }

    static SafUri tree (const gc::String& treeUriString)
    {
        SafUri out;
        if (treeUriString.isNotEmpty())
        {
            out.kind = SafUriKind::tree;
            out.text = treeUriString;
            out.treeText = treeUriString;
        }
        return out;
    }

    static SafUri treeChild (const SafUri& treeUri, const gc::String& childUriString)
    {
        SafUri out;
        if (childUriString.isNotEmpty())
        {
            out.kind = SafUriKind::document;
            out.text = childUriString;
            out.treeText = treeUri.text;
        }
        return out;
    }
};

struct SafInfo final
{
    bool exists = false;
    bool isFile = false;
    bool isDirectory = false;
    bool canRead = false;
    bool canWrite = false;
    gc::String displayName;
};
} // namespace gc::shell::android
