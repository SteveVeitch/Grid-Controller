// Story 43 (Epic 3): gc::ZipReader / gc::ZipWriter over miniz.
#include "project/Zip.h"

#include <ctime>
#include <cstring>
#include <utility>

#include "miniz.h"

namespace gc
{
namespace
{
std::int64_t daysFromCivil (int year, int month, int day) noexcept
{
    // Days since 1970-01-01 for a proleptic Gregorian civil date (month 1..12).
    year -= month <= 2 ? 1 : 0;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned> (year - era * 400);
    const unsigned doy = (153u * static_cast<unsigned> (month + (month > 2 ? -3 : 9)) + 2u) / 5u
                         + static_cast<unsigned> (day) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return static_cast<std::int64_t> (era) * 146097 + static_cast<std::int64_t> (doe) - 719468;
}

// miniz converts a DOS timestamp through the host local-time routines. To keep
// the metadata time-zone independent, recover the wall-clock fields miniz
// produced and read them as UTC.
std::int64_t dosTimestampAsUtcMs (MZ_TIME_T timeValue) noexcept
{
    std::tm tmValue {};
#ifdef _MSC_VER
    localtime_s (&tmValue, &timeValue);
#else
    localtime_r (&timeValue, &tmValue);
#endif
    const std::int64_t days = daysFromCivil (tmValue.tm_year + 1900, tmValue.tm_mon + 1, tmValue.tm_mday);
    return ((days * 24 + tmValue.tm_hour) * 60 + tmValue.tm_min) * 60000
           + static_cast<std::int64_t> (tmValue.tm_sec) * 1000;
}

// The fixed timestamp written into every archive entry: a time_t whose local
// calendar fields are 1980-01-01 00:00:00, so the DOS date/time fields are
// always the epoch-safe minimum whatever the host time zone.
MZ_TIME_T fixedDosEpochTime()
{
    std::tm tmValue {};
    tmValue.tm_year = 1980 - 1900;
    tmValue.tm_mon = 0;
    tmValue.tm_mday = 1;
    tmValue.tm_hour = 0;
    tmValue.tm_min = 0;
    tmValue.tm_sec = 0;
    tmValue.tm_isdst = -1;
    return std::mktime (&tmValue);
}
} // namespace

//==============================================================================
// ZipReader
//==============================================================================
struct ZipReader::Impl
{
    mz_zip_archive zip {};
    bool valid = false;

    Impl (const void* data, std::size_t size)
    {
        mz_zip_zero_struct (&zip);
        if (data != nullptr && size > 0)
            valid = mz_zip_reader_init_mem (&zip, data, size, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY) == MZ_TRUE;
    }

    ~Impl()
    {
        if (valid)
            mz_zip_reader_end (&zip);
    }
};

ZipReader::ZipReader (const void* data, std::size_t size)
    : impl_ (std::make_unique<Impl> (data, size))
{
    if (! impl_->valid)
        return;

    const mz_uint count = mz_zip_reader_get_num_files (&impl_->zip);
    entries_.reserve (count);
    for (mz_uint i = 0; i < count; ++i)
    {
        mz_zip_archive_file_stat stat {};
        if (mz_zip_reader_file_stat (&impl_->zip, i, &stat) != MZ_TRUE)
            continue;

        ZipEntry entry;
        entry.filename = gc::String (stat.m_filename);
        entry.uncompressedSize = static_cast<std::int64_t> (stat.m_uncomp_size);
        entry.compressedSize = static_cast<std::int64_t> (stat.m_comp_size);
        entry.crc32 = static_cast<std::uint32_t> (stat.m_crc32);
        entry.externalFileAttributes = static_cast<std::uint32_t> (stat.m_external_attr);
        entry.compressionMethod = static_cast<std::uint16_t> (stat.m_method);
        entry.isDirectory = stat.m_is_directory == MZ_TRUE || entry.filename.endsWithChar ('/');
        entry.isSymbolicLink = ((entry.externalFileAttributes >> 16) & 0xf000u) == 0xa000u;
        entry.fileTimeMs = dosTimestampAsUtcMs (stat.m_time);
        entries_.push_back (std::move (entry));
    }
}

ZipReader::~ZipReader() = default;

const ZipEntry* ZipReader::getEntry (int index) const noexcept
{
    if (index < 0 || index >= static_cast<int> (entries_.size()))
        return nullptr;
    return &entries_[static_cast<std::size_t> (index)];
}

const ZipEntry* ZipReader::getEntry (const gc::String& filename) const noexcept
{
    for (const auto& entry : entries_)
        if (entry.filename == filename)
            return &entry;
    return nullptr;
}

ZipReader::ReadStatus ZipReader::readEntry (int index, std::vector<char>& outBytes, std::size_t maxBytes)
{
    outBytes.clear();
    if (! impl_ || ! impl_->valid || index < 0 || index >= static_cast<int> (entries_.size()))
        return ReadStatus::notFound;

    mz_zip_reader_extract_iter_state* state =
        mz_zip_reader_extract_iter_new (&impl_->zip, static_cast<mz_uint> (index), 0);
    if (state == nullptr)
        return ReadStatus::openFailed;

    bool tooLarge = false;
    char buffer[64 * 1024];
    for (;;)
    {
        const std::size_t got = mz_zip_reader_extract_iter_read (state, buffer, sizeof (buffer));
        if (got == 0)
            break;
        if (outBytes.size() + got > maxBytes)
        {
            tooLarge = true;
            break;
        }
        outBytes.insert (outBytes.end(), buffer, buffer + got);
    }

    const bool complete = mz_zip_reader_extract_iter_free (state) == MZ_TRUE;
    if (tooLarge)
    {
        outBytes.clear();
        return ReadStatus::tooLarge;
    }
    if (! complete)
    {
        outBytes.clear();
        return ReadStatus::corrupt;
    }
    return ReadStatus::ok;
}

//==============================================================================
// ZipWriter
//==============================================================================
struct ZipWriter::Impl
{
    mz_zip_archive zip {};
    bool started = false;
    bool finished = false;

    Impl()
    {
        mz_zip_zero_struct (&zip);
        started = mz_zip_writer_init_heap (&zip, 0, 0) == MZ_TRUE;
    }

    ~Impl()
    {
        if (started)
            mz_zip_writer_end (&zip);
    }
};

ZipWriter::ZipWriter() : impl_ (std::make_unique<Impl>()) {}

ZipWriter::~ZipWriter() = default;

bool ZipWriter::addEntry (const gc::String& archiveName, const void* data, std::size_t size, int compressionLevel)
{
    if (! impl_ || ! impl_->started || impl_->finished)
        return false;
    if (size > 0 && data == nullptr)
        return false;

    MZ_TIME_T fixedTime = fixedDosEpochTime();
    const mz_uint level = compressionLevel <= 0
                              ? static_cast<mz_uint> (MZ_NO_COMPRESSION)
                              : static_cast<mz_uint> (compressionLevel > 10 ? 10 : compressionLevel);
    return mz_zip_writer_add_mem_ex_v2 (&impl_->zip, archiveName.toRawUTF8(), data, size, nullptr, 0, level, 0, 0,
                                        &fixedTime, nullptr, 0, nullptr, 0)
           == MZ_TRUE;
}

bool ZipWriter::finish (std::vector<char>& outArchive)
{
    if (! impl_ || ! impl_->started || impl_->finished)
        return false;

    impl_->finished = true;
    void* data = nullptr;
    std::size_t size = 0;
    if (mz_zip_writer_finalize_heap_archive (&impl_->zip, &data, &size) != MZ_TRUE)
        return false;

    if (data != nullptr && size > 0)
        outArchive.assign (static_cast<const char*> (data), static_cast<const char*> (data) + size);
    else
        outArchive.clear();
    return true;
}
} // namespace gc
