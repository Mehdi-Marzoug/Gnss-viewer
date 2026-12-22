#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace gnss::core {

/// High-performance random-access & chunked streaming file reader.
/// Never loads the entire file into memory.
/// On POSIX/Linux, uses pread() so concurrent random reads are lock-free and
/// do not mutate a shared file cursor.
class FileReader {
public:
    FileReader() = default;
    ~FileReader();

    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;
    FileReader(FileReader&& other) noexcept;
    FileReader& operator=(FileReader&& other) noexcept;

    /// Open a file for read-only access. Returns false on failure and sets error_out.
    bool open(const std::filesystem::path& path, std::string* error_out = nullptr);
    void close();

    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] uint64_t size() const noexcept { return file_size_; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /// Read up to `length` bytes starting at `offset` into `buffer`.
    /// Returns the number of bytes actually read.
    [[nodiscard]] size_t read_at(uint64_t offset, std::span<char> buffer) const;

    /// Convenience helper returning a std::string slice of the file.
    [[nodiscard]] std::string read_string(uint64_t offset, size_t length) const;

    /// Stream the file from `start_offset` in chunks of `chunk_size` bytes.
    /// Callback receives (chunk_data, chunk_file_offset). Return false to stop early.
    bool stream_chunks(
        uint64_t start_offset,
        size_t chunk_size,
        const std::function<bool(std::span<const char>, uint64_t)>& callback) const;

private:
    std::filesystem::path path_;
    uint64_t file_size_ = 0;
#ifdef _WIN32
    void* handle_ = nullptr; // FILE*
#else
    int fd_ = -1;
#endif
};

} // namespace gnss::core
