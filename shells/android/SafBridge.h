// Story 49 (Epic 3 P4, D49-c): our own SAF bridge replacing the toolkit's
// document classes. Content URIs are queried and opened through the cached
// application context and ContentResolver; plain files use POSIX calls.
// Every entry point attaches the calling thread to the cached JavaVM, so the
// import thread can use the bridge without a UI-thread hop.
#pragma once

#include "SafUri.h"

#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace gc::shell::android
{
class SafInputStream
{
public:
    virtual ~SafInputStream() = default;
    // The adapters' existing contract: > 0 bytes read, 0 at the end of the
    // document, < 0 on a stream error.
    virtual int read (void* destination, int maxBytes) = 0;
    [[nodiscard]] virtual std::int64_t position() const = 0;
};

class SafOutputStream
{
public:
    virtual ~SafOutputStream() = default;
    virtual bool write (const void* source, std::size_t numBytes) = 0;
    virtual bool flush() = 0;
};

namespace SafBridge
{
    // Once, from shellMain(): stores the Application context as a global ref.
    void bindContext (JNIEnv* env, jobject applicationContext) noexcept;

    [[nodiscard]] SafUri fromFile (const gc::String& absolutePath);
    [[nodiscard]] SafUri fromDocument (const gc::String& uriString);
    [[nodiscard]] SafUri fromTree (const gc::String& treeUriString);

    // false = the query/stat failed; out stays defaulted.
    [[nodiscard]] bool info (const SafUri& uri, SafInfo& out) noexcept;

    [[nodiscard]] std::unique_ptr<SafInputStream> openInputStream (const SafUri& uri) noexcept;
    [[nodiscard]] std::unique_ptr<SafOutputStream> openOutputStream (const SafUri& uri) noexcept;

    // One level of a picked tree/document directory: (display name, child).
    [[nodiscard]] std::vector<std::pair<gc::String, SafUri>> childDocuments (const SafUri& directory) noexcept;

    [[nodiscard]] bool deleteDocument (const SafUri& uri) noexcept;
}
} // namespace gc::shell::android
