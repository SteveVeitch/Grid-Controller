// Story 49 (Epic 3 P4, D49-c): the SAF bridge (see header). A thin JNI layer
// over ContentResolver / DocumentsContract for content URIs plus POSIX calls
// for plain app-scoped files; the three SAF adapters and the smoke flows call
// it exactly as they used the toolkit's AndroidDocument API.

#include "SafBridge.h"

#include "AndroidHost.h"
#include "base/Path.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace gc::shell::android
{
namespace
{
jobject g_appContext = nullptr;   // global ref to the Application context

struct LocalRef final
{
    JNIEnv* env = nullptr;
    jobject ref = nullptr;

    LocalRef() = default;
    LocalRef (JNIEnv* envIn, jobject refIn) : env (envIn), ref (refIn) {}
    LocalRef (const LocalRef&) = delete;
    LocalRef& operator= (const LocalRef&) = delete;
    ~LocalRef() { reset(); }

    void reset (jobject newRef = nullptr)
    {
        if (ref != nullptr && env != nullptr)
            env->DeleteLocalRef (ref);
        ref = newRef;
    }

    [[nodiscard]] jobject get() const noexcept { return ref; }
    [[nodiscard]] jclass cls() const noexcept { return static_cast<jclass> (ref); }
};

bool clearException (JNIEnv* env)
{
    if (env == nullptr || ! env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

gc::String fromJString (JNIEnv* env, jstring value)
{
    if (env == nullptr || value == nullptr)
        return {};
    const char* chars = env->GetStringUTFChars (value, nullptr);
    if (chars == nullptr)
    {
        clearException (env);
        return {};
    }
    gc::String out (chars);
    env->ReleaseStringUTFChars (value, chars);
    return out;
}

jstring newJString (JNIEnv* env, const gc::String& text)
{
    if (env == nullptr)
        return nullptr;
    jstring result = env->NewStringUTF (text.toRawUTF8());
    if (result == nullptr)
        clearException (env);
    return result;
}

jobject parseUri (JNIEnv* env, const gc::String& text)
{
    LocalRef uriClass (env, env->FindClass ("android/net/Uri"));
    if (uriClass.get() == nullptr || clearException (env))
        return nullptr;

    jmethodID parse = env->GetStaticMethodID (uriClass.cls(), "parse",
                                              "(Ljava/lang/String;)Landroid/net/Uri;");
    if (parse == nullptr || clearException (env))
        return nullptr;

    LocalRef textRef (env, newJString (env, text));
    if (textRef.get() == nullptr)
        return nullptr;

    jobject uri = env->CallStaticObjectMethod (uriClass.cls(), parse, static_cast<jstring> (textRef.get()));
    if (clearException (env))
        return nullptr;
    return uri;
}

gc::String uriToString (JNIEnv* env, jobject javaUri)
{
    LocalRef uriClass (env, env->FindClass ("android/net/Uri"));
    if (uriClass.get() == nullptr || clearException (env))
        return {};
    jmethodID toString = env->GetMethodID (uriClass.cls(), "toString", "()Ljava/lang/String;");
    if (toString == nullptr || clearException (env))
        return {};
    LocalRef text (env, env->CallObjectMethod (javaUri, toString));
    if (clearException (env) || text.get() == nullptr)
        return {};
    return fromJString (env, static_cast<jstring> (text.get()));
}

jobject contentResolver (JNIEnv* env)
{
    if (g_appContext == nullptr)
        return nullptr;

    LocalRef ctxClass (env, env->GetObjectClass (g_appContext));
    if (ctxClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID getResolver = env->GetMethodID (ctxClass.cls(), "getContentResolver",
                                              "()Landroid/content/ContentResolver;");
    if (getResolver == nullptr || clearException (env))
        return nullptr;
    jobject resolver = env->CallObjectMethod (g_appContext, getResolver);
    if (clearException (env))
        return nullptr;
    return resolver;
}

// The Java document URI for a tree pick is its root document; for a document
// it is the URI itself.
jobject documentUriFor (JNIEnv* env, const SafUri& uri)
{
    jobject parsed = parseUri (env, uri.text);
    if (parsed == nullptr || uri.kind != SafUriKind::tree)
        return parsed;

    LocalRef parsedRef (env, parsed);
    LocalRef docsClass (env, env->FindClass ("android/provider/DocumentsContract"));
    if (docsClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID getTreeId = env->GetStaticMethodID (docsClass.cls(), "getTreeDocumentId",
                                                  "(Landroid/net/Uri;)Ljava/lang/String;");
    jmethodID buildUsingTree = env->GetStaticMethodID (
        docsClass.cls(), "buildDocumentUriUsingTree",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;");
    if (getTreeId == nullptr || buildUsingTree == nullptr || clearException (env))
        return nullptr;

    LocalRef treeId (env, env->CallStaticObjectMethod (docsClass.cls(), getTreeId, parsedRef.get()));
    if (clearException (env) || treeId.get() == nullptr)
        return nullptr;
    jobject doc = env->CallStaticObjectMethod (docsClass.cls(), buildUsingTree,
                                               parsedRef.get(), static_cast<jstring> (treeId.get()));
    if (clearException (env))
        return nullptr;
    return doc;
}

// A non-owning cursor wrapper inside one query.
class Cursor final
{
public:
    Cursor (JNIEnv* env, jobject resolver, jobject uri, jobjectArray projection)
        : env (env)
    {
        LocalRef resolverClass (env, env->GetObjectClass (resolver));
        if (resolverClass.get() == nullptr || clearException (env))
            return;
        jmethodID query = env->GetMethodID (
            resolverClass.cls(), "query",
            "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)"
            "Landroid/database/Cursor;");
        if (query == nullptr || clearException (env))
            return;
        cursor = env->CallObjectMethod (resolver, query, uri, projection, nullptr, nullptr, nullptr);
        if (clearException (env) || cursor == nullptr)
        {
            cursor = nullptr;
            return;
        }
        LocalRef cursorClass (env, env->GetObjectClass (cursor));
        if (cursorClass.get() == nullptr || clearException (env))
            return;
        moveToFirstId = env->GetMethodID (cursorClass.cls(), "moveToFirst", "()Z");
        moveToNextId = env->GetMethodID (cursorClass.cls(), "moveToNext", "()Z");
        getColumnIndexId = env->GetMethodID (cursorClass.cls(), "getColumnIndex", "(Ljava/lang/String;)I");
        getStringId = env->GetMethodID (cursorClass.cls(), "getString", "(I)Ljava/lang/String;");
        closeId = env->GetMethodID (cursorClass.cls(), "close", "()V");
        if (clearException (env))
            closeId = nullptr;
    }

    Cursor (const Cursor&) = delete;
    Cursor& operator= (const Cursor&) = delete;

    ~Cursor()
    {
        if (cursor != nullptr)
        {
            if (closeId != nullptr)
            {
                env->CallVoidMethod (cursor, closeId);
                clearException (env);
            }
            env->DeleteLocalRef (cursor);
        }
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return cursor != nullptr && moveToFirstId != nullptr && moveToNextId != nullptr;
    }

    bool first()
    {
        if (! valid())
            return false;
        const jboolean moved = env->CallBooleanMethod (cursor, moveToFirstId);
        return ! clearException (env) && moved == JNI_TRUE;
    }

    bool next()
    {
        if (! valid())
            return false;
        const jboolean moved = env->CallBooleanMethod (cursor, moveToNextId);
        return ! clearException (env) && moved == JNI_TRUE;
    }

    jint columnIndex (const char* name) const
    {
        if (cursor == nullptr || getColumnIndexId == nullptr)
            return -1;
        LocalRef nameRef (env, newJString (env, gc::String (name)));
        if (nameRef.get() == nullptr)
            return -1;
        const jint index = env->CallIntMethod (cursor, getColumnIndexId,
                                               static_cast<jstring> (nameRef.get()));
        if (clearException (env))
            return -1;
        return index;
    }

    gc::String stringAt (jint index) const
    {
        if (cursor == nullptr || getStringId == nullptr || index < 0)
            return {};
        LocalRef value (env, env->CallObjectMethod (cursor, getStringId, index));
        if (clearException (env) || value.get() == nullptr)
            return {};
        return fromJString (env, static_cast<jstring> (value.get()));
    }

private:
    JNIEnv* env = nullptr;
    jobject cursor = nullptr;
    jmethodID moveToFirstId = nullptr;
    jmethodID moveToNextId = nullptr;
    jmethodID getColumnIndexId = nullptr;
    jmethodID getStringId = nullptr;
    jmethodID closeId = nullptr;
};

jobjectArray makeProjection (JNIEnv* env, const char* const* columns, int count)
{
    LocalRef stringClass (env, env->FindClass ("java/lang/String"));
    if (stringClass.get() == nullptr || clearException (env))
        return nullptr;
    jobjectArray projection = env->NewObjectArray (count, stringClass.cls(), nullptr);
    if (projection == nullptr || clearException (env))
        return nullptr;
    for (int i = 0; i < count; ++i)
    {
        LocalRef name (env, newJString (env, gc::String (columns[i])));
        if (name.get() == nullptr)
            continue;
        env->SetObjectArrayElement (projection, i, name.get());
        if (clearException (env))
        {
            env->DeleteLocalRef (projection);
            return nullptr;
        }
    }
    return projection;
}

bool queryInfo (JNIEnv* env, jobject javaUri, SafInfo& out)
{
    out = {};
    LocalRef resolver (env, contentResolver (env));
    if (resolver.get() == nullptr)
        return false;

    const char* columns[] = { "flags", "_display_name", "mime_type", "document_id", "last_modified", "_size" };
    LocalRef projection (env, makeProjection (env, columns, 6));
    if (projection.get() == nullptr)
        return false;

    Cursor cursor (env, resolver.get(), javaUri, static_cast<jobjectArray> (projection.get()));
    if (! cursor.valid() || ! cursor.first())
        return false;

    out.exists = true;
    out.displayName = cursor.stringAt (cursor.columnIndex ("_display_name"));
    const gc::String mime = cursor.stringAt (cursor.columnIndex ("mime_type"));
    out.isDirectory = mime == "vnd.android.document/directory";
    out.isFile = ! out.isDirectory;

    // Permissions through the Application context (the toolkit's rule:
    // checkCallingOrSelfUriPermission == PERMISSION_GRANTED).
    LocalRef ctxClass (env, env->GetObjectClass (g_appContext));
    if (ctxClass.get() != nullptr && ! clearException (env))
    {
        jmethodID checkPermission = env->GetMethodID (
            ctxClass.cls(), "checkCallingOrSelfUriPermission", "(Landroid/net/Uri;I)I");
        if (checkPermission != nullptr && ! clearException (env))
        {
            const jint readResult = env->CallIntMethod (g_appContext, checkPermission,
                                                       javaUri, static_cast<jint> (1));
            if (! clearException (env))
                out.canRead = readResult == 0;
            const jint writeResult = env->CallIntMethod (g_appContext, checkPermission,
                                                        javaUri, static_cast<jint> (2));
            if (! clearException (env))
                out.canWrite = writeResult == 0;
        }
    }
    return true;
}

class FdInputStream final : public SafInputStream
{
public:
    FdInputStream (int fdIn, jobject pfdGlobalIn)
        : fd (fdIn), pfd (pfdGlobalIn) {}

    ~FdInputStream() override
    {
        if (pfd != nullptr)
        {
            ScopedEnv scoped;
            JNIEnv* env = scoped.get();
            if (env != nullptr)
            {
                jclass cls = env->GetObjectClass (pfd);
                if (cls != nullptr)
                {
                    jmethodID close = env->GetMethodID (cls, "close", "()V");
                    if (close != nullptr)
                    {
                        env->CallVoidMethod (pfd, close);
                        if (env->ExceptionCheck())
                            env->ExceptionClear();
                    }
                    env->DeleteLocalRef (cls);
                }
                else
                {
                    env->ExceptionClear();
                }
                env->DeleteGlobalRef (pfd);
            }
        }
        else if (fd >= 0)
        {
            ::close (fd);
        }
        pfd = nullptr;
        fd = -1;
    }

    int read (void* destination, int maxBytes) override
    {
        if (fd < 0 || destination == nullptr || maxBytes <= 0)
            return maxBytes <= 0 ? 0 : -1;
        for (;;)
        {
            const ssize_t got = ::read (fd, destination, static_cast<std::size_t> (maxBytes));
            if (got < 0)
            {
                if (errno == EINTR)
                    continue;
                return -1;
            }
            positionValue += static_cast<std::int64_t> (got);
            return static_cast<int> (got);
        }
    }

    [[nodiscard]] std::int64_t position() const override { return positionValue; }

private:
    int fd = -1;
    jobject pfd = nullptr;
    std::int64_t positionValue = 0;
};

class FdOutputStream final : public SafOutputStream
{
public:
    FdOutputStream (int fdIn, jobject pfdGlobalIn)
        : fd (fdIn), pfd (pfdGlobalIn) {}

    ~FdOutputStream() override
    {
        if (pfd != nullptr)
        {
            ScopedEnv scoped;
            JNIEnv* env = scoped.get();
            if (env != nullptr)
            {
                jclass cls = env->GetObjectClass (pfd);
                if (cls != nullptr)
                {
                    jmethodID close = env->GetMethodID (cls, "close", "()V");
                    if (close != nullptr)
                    {
                        env->CallVoidMethod (pfd, close);
                        if (env->ExceptionCheck())
                            env->ExceptionClear();
                    }
                    env->DeleteLocalRef (cls);
                }
                else
                {
                    env->ExceptionClear();
                }
                env->DeleteGlobalRef (pfd);
            }
        }
        else if (fd >= 0)
        {
            ::close (fd);
        }
        pfd = nullptr;
        fd = -1;
    }

    bool write (const void* source, std::size_t numBytes) override
    {
        if (fd < 0 || (numBytes > 0 && source == nullptr))
            return false;
        const auto* bytes = static_cast<const char*> (source);
        std::size_t written = 0;
        while (written < numBytes)
        {
            const ssize_t n = ::write (fd, bytes + written, numBytes - written);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                return false;
            }
            if (n == 0)
                return false;
            written += static_cast<std::size_t> (n);
        }
        return true;
    }

    bool flush() override
    {
        if (fd < 0)
            return false;
        if (::fsync (fd) == 0)
            return true;
        // Some providers back the descriptor with a pipe/stream where fsync
        // is not applicable; that is not a lost-write signal.
        return errno == EINVAL || errno == ENOTSUP || errno == EROFS;
    }

private:
    int fd = -1;
    jobject pfd = nullptr;
};
} // namespace

void SafBridge::bindContext (JNIEnv* env, jobject applicationContext) noexcept
{
    if (env == nullptr || applicationContext == nullptr)
        return;

    if (g_appContext != nullptr)
    {
        env->DeleteGlobalRef (g_appContext);
        g_appContext = nullptr;
    }
    g_appContext = env->NewGlobalRef (applicationContext);
}

SafUri SafBridge::fromFile (const gc::String& absolutePath)
{
    return SafUri::file (absolutePath);
}

SafUri SafBridge::fromDocument (const gc::String& uriString)
{
    if (uriString.isEmpty() || g_appContext == nullptr)
        return {};

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return {};

    LocalRef uri (env, parseUri (env, uriString));
    if (uri.get() == nullptr)
        return {};

    LocalRef docsClass (env, env->FindClass ("android/provider/DocumentsContract"));
    if (docsClass.get() == nullptr || clearException (env))
        return {};

    jmethodID isDocument = env->GetStaticMethodID (docsClass.cls(), "isDocumentUri",
                                                   "(Landroid/content/Context;Landroid/net/Uri;)Z");
    if (isDocument == nullptr || clearException (env))
        return {};

    const jboolean ok = env->CallStaticBooleanMethod (docsClass.cls(), isDocument,
                                                      g_appContext, uri.get());
    if (clearException (env) || ok != JNI_TRUE)
        return {};
    return SafUri::document (uriString);
}

SafUri SafBridge::fromTree (const gc::String& treeUriString)
{
    if (treeUriString.isEmpty())
        return {};
    return SafUri::tree (treeUriString);
}

bool SafBridge::info (const SafUri& uri, SafInfo& out) noexcept
{
    out = {};
    if (! uri.isValid())
        return false;

    if (uri.kind == SafUriKind::file)
    {
        const char* path = uri.text.toRawUTF8();
        struct stat st {};
        if (::stat (path, &st) != 0)
            return true;   // absent: exists stays false (the old fromFile + exists contract)
        out.exists = true;
        out.isDirectory = S_ISDIR (st.st_mode);
        out.isFile = S_ISREG (st.st_mode);
        out.canRead = ::access (path, R_OK) == 0;
        out.canWrite = ::access (path, W_OK) == 0;
        out.displayName = gc::Path (uri.text).getFileName();
        return true;
    }

    if (g_appContext == nullptr)
        return false;

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return false;

    LocalRef docUri (env, documentUriFor (env, uri));
    if (docUri.get() == nullptr)
        return false;
    return queryInfo (env, docUri.get(), out);
}

std::unique_ptr<SafInputStream> SafBridge::openInputStream (const SafUri& uri) noexcept
{
    if (! uri.isValid())
        return nullptr;

    if (uri.kind == SafUriKind::file)
    {
        const int fd = ::open (uri.text.toRawUTF8(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return nullptr;
        return std::make_unique<FdInputStream> (fd, nullptr);
    }

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return nullptr;

    LocalRef docUri (env, documentUriFor (env, uri));
    if (docUri.get() == nullptr)
        return nullptr;
    LocalRef resolver (env, contentResolver (env));
    if (resolver.get() == nullptr)
        return nullptr;
    LocalRef resolverClass (env, env->GetObjectClass (resolver.get()));
    if (resolverClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID openFd = env->GetMethodID (
        resolverClass.cls(), "openFileDescriptor",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/os/ParcelFileDescriptor;");
    if (openFd == nullptr || clearException (env))
        return nullptr;

    LocalRef mode (env, newJString (env, gc::String ("r")));
    if (mode.get() == nullptr)
        return nullptr;
    LocalRef pfd (env, env->CallObjectMethod (resolver.get(), openFd, docUri.get(),
                                              static_cast<jstring> (mode.get())));
    if (clearException (env) || pfd.get() == nullptr)
        return nullptr;

    LocalRef fdClass (env, env->FindClass ("android/os/ParcelFileDescriptor"));
    if (fdClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID getFd = env->GetMethodID (fdClass.cls(), "getFd", "()I");
    if (getFd == nullptr || clearException (env))
        return nullptr;
    const jint fd = env->CallIntMethod (pfd.get(), getFd);
    if (clearException (env) || fd < 0)
        return nullptr;

    jobject pfdGlobal = env->NewGlobalRef (pfd.get());
    if (pfdGlobal == nullptr)
        return nullptr;
    return std::make_unique<FdInputStream> (static_cast<int> (fd), pfdGlobal);
}

std::unique_ptr<SafOutputStream> SafBridge::openOutputStream (const SafUri& uri) noexcept
{
    if (! uri.isValid())
        return nullptr;

    if (uri.kind == SafUriKind::file)
    {
        const int fd = ::open (uri.text.toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0)
            return nullptr;
        return std::make_unique<FdOutputStream> (fd, nullptr);
    }

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return nullptr;

    LocalRef docUri (env, documentUriFor (env, uri));
    if (docUri.get() == nullptr)
        return nullptr;
    LocalRef resolver (env, contentResolver (env));
    if (resolver.get() == nullptr)
        return nullptr;
    LocalRef resolverClass (env, env->GetObjectClass (resolver.get()));
    if (resolverClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID openFd = env->GetMethodID (
        resolverClass.cls(), "openFileDescriptor",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/os/ParcelFileDescriptor;");
    if (openFd == nullptr || clearException (env))
        return nullptr;

    LocalRef pfd;
    for (const char* modeText : { "wt", "w" })
    {
        LocalRef mode (env, newJString (env, gc::String (modeText)));
        if (mode.get() == nullptr)
            continue;
        LocalRef candidate (env, env->CallObjectMethod (resolver.get(), openFd, docUri.get(),
                                                        static_cast<jstring> (mode.get())));
        if (clearException (env))
            continue;
        if (candidate.get() != nullptr)
        {
            pfd.reset (candidate.get());
            candidate.ref = nullptr;
            break;
        }
    }
    if (pfd.get() == nullptr)
        return nullptr;

    LocalRef fdClass (env, env->FindClass ("android/os/ParcelFileDescriptor"));
    if (fdClass.get() == nullptr || clearException (env))
        return nullptr;
    jmethodID getFd = env->GetMethodID (fdClass.cls(), "getFd", "()I");
    if (getFd == nullptr || clearException (env))
        return nullptr;
    const jint fd = env->CallIntMethod (pfd.get(), getFd);
    if (clearException (env) || fd < 0)
        return nullptr;

    jobject pfdGlobal = env->NewGlobalRef (pfd.get());
    if (pfdGlobal == nullptr)
        return nullptr;
    return std::make_unique<FdOutputStream> (static_cast<int> (fd), pfdGlobal);
}

std::vector<std::pair<gc::String, SafUri>> SafBridge::childDocuments (const SafUri& directory) noexcept
{
    std::vector<std::pair<gc::String, SafUri>> out;
    if (! directory.isValid() || directory.kind == SafUriKind::file || g_appContext == nullptr)
        return out;

    const gc::String treeString = directory.kind == SafUriKind::tree ? directory.text : directory.treeText;
    if (treeString.isEmpty())
        return out;

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return out;

    LocalRef treeUri (env, parseUri (env, treeString));
    LocalRef docUri (env, documentUriFor (env, directory));
    if (treeUri.get() == nullptr || docUri.get() == nullptr)
        return out;

    LocalRef docsClass (env, env->FindClass ("android/provider/DocumentsContract"));
    if (docsClass.get() == nullptr || clearException (env))
        return out;
    jmethodID getDocId = env->GetStaticMethodID (docsClass.cls(), "getDocumentId",
                                                 "(Landroid/net/Uri;)Ljava/lang/String;");
    jmethodID buildChildren = env->GetStaticMethodID (
        docsClass.cls(), "buildChildDocumentsUriUsingTree",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;");
    jmethodID buildDocUsingTree = env->GetStaticMethodID (
        docsClass.cls(), "buildDocumentUriUsingTree",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;");
    if (getDocId == nullptr || buildChildren == nullptr || buildDocUsingTree == nullptr
        || clearException (env))
        return out;

    LocalRef parentId (env, env->CallStaticObjectMethod (docsClass.cls(), getDocId, docUri.get()));
    if (clearException (env) || parentId.get() == nullptr)
        return out;
    LocalRef childrenUri (env, env->CallStaticObjectMethod (docsClass.cls(), buildChildren,
                                                            treeUri.get(),
                                                            static_cast<jstring> (parentId.get())));
    if (clearException (env) || childrenUri.get() == nullptr)
        return out;

    LocalRef resolver (env, contentResolver (env));
    if (resolver.get() == nullptr)
        return out;

    const char* columns[] = { "document_id", "_display_name" };
    LocalRef projection (env, makeProjection (env, columns, 2));
    if (projection.get() == nullptr)
        return out;

    Cursor cursor (env, resolver.get(), childrenUri.get(),
                   static_cast<jobjectArray> (projection.get()));
    if (! cursor.valid())
        return out;

    const jint idIndex = cursor.columnIndex ("document_id");
    const jint nameIndex = cursor.columnIndex ("_display_name");
    const SafUri treeHandle = SafUri::tree (treeString);

    auto readRow = [&]
    {
        const gc::String documentId = cursor.stringAt (idIndex);
        if (documentId.isEmpty())
            return;
        LocalRef idRef (env, newJString (env, documentId));
        if (idRef.get() == nullptr)
            return;
        LocalRef childUri (env, env->CallStaticObjectMethod (docsClass.cls(), buildDocUsingTree,
                                                             treeUri.get(),
                                                             static_cast<jstring> (idRef.get())));
        if (clearException (env) || childUri.get() == nullptr)
            return;
        const gc::String childText = uriToString (env, childUri.get());
        if (childText.isEmpty())
            return;
        gc::String name = cursor.stringAt (nameIndex);
        if (name.isEmpty())
            name = documentId;
        out.emplace_back (std::move (name), SafUri::treeChild (treeHandle, childText));
    };

    if (cursor.first())
    {
        readRow();
        while (cursor.next())
            readRow();
    }
    return out;
}

bool SafBridge::deleteDocument (const SafUri& uri) noexcept
{
    if (! uri.isValid())
        return false;

    if (uri.kind == SafUriKind::file)
        return ::unlink (uri.text.toRawUTF8()) == 0;

    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr || g_appContext == nullptr)
        return false;

    LocalRef docUri (env, documentUriFor (env, uri));
    if (docUri.get() == nullptr)
        return false;
    LocalRef resolver (env, contentResolver (env));
    if (resolver.get() == nullptr)
        return false;
    LocalRef docsClass (env, env->FindClass ("android/provider/DocumentsContract"));
    if (docsClass.get() == nullptr || clearException (env))
        return false;
    jmethodID deleteDoc = env->GetStaticMethodID (docsClass.cls(), "deleteDocument",
                                                  "(Landroid/content/ContentResolver;Landroid/net/Uri;)Z");
    if (deleteDoc == nullptr || clearException (env))
        return false;
    const jboolean removed = env->CallStaticBooleanMethod (docsClass.cls(), deleteDoc,
                                                           resolver.get(), docUri.get());
    if (clearException (env))
        return false;
    return removed == JNI_TRUE;
}
} // namespace gc::shell::android
