#include "stdafx.h"
#include "stream_reader.h"
#include "xrCore/_std_extensions.h"

#if defined(XR_PLATFORM_POSIX)
#include <cerrno>
#include <sys/mman.h>
#endif

#if defined(XR_PLATFORM_WINDOWS)
void CStreamReader::construct(const HANDLE& file_mapping_handle, const size_t& start_offset, const size_t& file_size,
    const size_t& archive_size, const size_t& window_size)
{
    m_file_mapping_handle = file_mapping_handle;
    m_start_offset = start_offset;
    m_file_size = file_size;
    m_archive_size = archive_size;
    m_window_size = std::max(window_size, static_cast<size_t>(FS.dwAllocGranularity));

    map(0);
}
#elif defined(XR_PLATFORM_POSIX)
void CStreamReader::construct(int file_mapping_handle, const size_t& start_offset, const size_t& file_size,
    const size_t& archive_size, const size_t& window_size)
{
    m_file_mapping_handle = file_mapping_handle;
    m_start_offset = start_offset;
    m_file_size = file_size;
    m_archive_size = archive_size;
    m_window_size = std::max(window_size, static_cast<size_t>(FS.dwAllocGranularity));

    map(0);
}
#else
#   error Select or add implementation for your platform
#endif

void CStreamReader::destroy() { unmap(); }
void CStreamReader::map(const size_t& new_offset)
{
    CHECK_OR_EXIT(new_offset <= m_file_size && m_archive_size > 0 &&
        m_start_offset <= m_archive_size && m_file_size <= m_archive_size - m_start_offset,
        "A streamed resource extends beyond the file that contains it");
    m_current_offset_from_start = new_offset;

    const size_t granularity = FS.dwAllocGranularity;
    const size_t pure_start_offset = m_start_offset + new_offset;
    // At an aligned EOF the previous page contains the cursor's one-past-end address.
    const size_t map_anchor = std::min(pure_start_offset, m_archive_size - 1);
    const size_t start_offset = map_anchor - map_anchor % granularity;
    size_t end_offset = pure_start_offset + std::min(m_window_size, m_archive_size - pure_start_offset);
    if (const size_t remainder = end_offset % granularity)
        end_offset += std::min(granularity - remainder, m_archive_size - end_offset);

    m_current_window_size = end_offset - start_offset;
#if defined(XR_PLATFORM_WINDOWS)
    m_current_map_view_of_file = static_cast<u8*>(MapViewOfFile(m_file_mapping_handle, FILE_MAP_READ,
        static_cast<DWORD>(static_cast<u64>(start_offset) >> 32), static_cast<DWORD>(start_offset),
        m_current_window_size));
    CHECK_OR_EXIT(m_current_map_view_of_file,
        make_string("Cannot map streamed resource at offset %zu (%zu bytes, error %lu)",
            start_offset, m_current_window_size, static_cast<unsigned long>(GetLastError())));
#elif defined(XR_PLATFORM_POSIX)
    m_current_map_view_of_file =
        static_cast<u8*>(::mmap(nullptr, m_current_window_size, PROT_READ, MAP_SHARED, m_file_mapping_handle, start_offset));
    CHECK_OR_EXIT(m_current_map_view_of_file != MAP_FAILED,
        make_string("Cannot map streamed resource at offset %zu (%zu bytes, errno %d)",
            start_offset, m_current_window_size, errno));
#else
#   error Select or add implementation for your platform
#endif
    m_current_pointer = m_current_map_view_of_file;

    const size_t difference = pure_start_offset - start_offset;
    m_current_window_size -= difference;
    m_current_pointer += difference;
    m_start_pointer = m_current_pointer;
}

void CStreamReader::seek(size_t offset)
{
    CHECK_OR_EXIT(offset <= m_file_size, "Seek beyond the end of a streamed resource");
    if (offset >= m_current_offset_from_start && offset - m_current_offset_from_start < m_current_window_size)
    {
        m_current_pointer = m_start_pointer + (offset - m_current_offset_from_start);
        return;
    }

    remap(offset);
}

void CStreamReader::advance(s64 offset)
{
    const size_t position = tell();
    CHECK_OR_EXIT(offset >= -static_cast<s64>(position) && offset <= elapsed(),
        "Seek beyond the bounds of a streamed resource");
    seek(static_cast<size_t>(static_cast<s64>(position) + offset));
}

void CStreamReader::r(void* destination, size_t buffer_size)
{
    CHECK_OR_EXIT(buffer_size <= static_cast<size_t>(elapsed()),
        "Read beyond the end of a streamed resource");
    auto* buffer = static_cast<u8*>(destination);
    while (buffer_size)
    {
        if (m_current_pointer == m_start_pointer + m_current_window_size)
            remap(tell());
        const size_t available = m_current_window_size - (m_current_pointer - m_start_pointer);
        const size_t bytes = std::min(available, buffer_size);
        memcpy(buffer, m_current_pointer, bytes);
        m_current_pointer += bytes;
        buffer += bytes;
        buffer_size -= bytes;
    }
}

CStreamReader* CStreamReader::open_chunk(const size_t& chunk_id)
{
    bool compressed;
    const auto size = find_chunk(chunk_id, &compressed);
    if (!size)
        return nullptr;

    CHECK_OR_EXIT(!compressed, make_string("Streamed chunk %zu is marked as compressed", chunk_id));
    CStreamReader* result = xr_new<CStreamReader>();
    result->construct(file_mapping_handle(), m_start_offset + tell(), size, m_archive_size, m_window_size);
    return (result);
}

#include "FS_impl.h"
u32 CStreamReader::find_chunk(u32 ID, bool* bCompressed)
{
    const auto size = inherited::find_chunk(ID, bCompressed);
    CHECK_OR_EXIT(size <= static_cast<size_t>(elapsed()),
        make_string("Chunk %u extends beyond the end of a streamed resource", ID));
    return static_cast<u32>(size);
}
void CStreamReader::r_stringZ(shared_str& dest)
{
    char* dest_str = nullptr;
    size_t current_str_size = 0;
    u8* end_str = nullptr;
    do
    {
        u8* end_ptr = m_start_pointer + m_current_window_size;
        end_str = m_current_pointer;
        while (end_str < end_ptr)
        {
            if ((*end_str == 0) && (!dest_str))
            {
                dest = reinterpret_cast<char*>(m_current_pointer);
                m_current_pointer = ++end_str;
                return;
            }
            else if (*end_str == 0)
            {
                ++end_str; // copying with ending zero
                break;
            }
            ++end_str;
        }
        if (!dest_str) // first iteration
            dest_str = static_cast<char*>(xr_alloca(4096));

        const size_t current_chunk_size = static_cast<size_t>(end_ptr - m_current_pointer);
        R_ASSERT(current_str_size + current_chunk_size <= 4096);

        CopyMemory(dest_str, m_current_pointer, current_chunk_size);
        current_str_size += current_chunk_size;
        remap(m_current_offset_from_start + current_chunk_size);
        VERIFY(m_current_pointer == m_start_pointer);
    } while (*(end_str - 1) == 0);
    dest = dest_str;
    m_current_pointer = end_str;
}
