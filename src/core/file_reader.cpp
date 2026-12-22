#include "core/file_reader.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>

#ifdef _WIN32
#include <cstdio>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace gnss::core {

FileReader::~FileReader() {
    close();
}

FileReader::FileReader(FileReader&& other) noexcept
    : path_(std::move(other.path_)),
      file_size_(other.file_size_),
#ifdef _WIN32
      handle_(other.handle_)
#else
      fd_(other.fd_)
#endif
{
    other.file_size_ = 0;
#ifdef _WIN32
    other.handle_ = nullptr;
#else
    other.fd_ = -1;
#endif
}

FileReader& FileReader::operator=(FileReader&& other) noexcept {
    if (this != &other) {
        close();
        path_ = std::move(other.path_);
        file_size_ = other.file_size_;
#ifdef _WIN32
        handle_ = other.handle_;
        other.handle_ = nullptr;
#else
        fd_ = other.fd_;
        other.fd_ = -1;
#endif
        other.file_size_ = 0;
    }
    return *this;
}

bool FileReader::open(const std::filesystem::path& path, std::string* error_out) {
    close();
    path_ = path;

#ifdef _WIN32
    FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) {
        if (error_out) *error_out = std::strerror(errno);
        return false;
    }
    if (_fseeki64(f, 0, SEEK_END) != 0) {
        if (error_out) *error_out = std::strerror(errno);
        std::fclose(f);
        return false;
    }
    const auto sz = _ftelli64(f);
    if (sz < 0) {
        if (error_out) *error_out = std::strerror(errno);
        std::fclose(f);
        return false;
    }
    file_size_ = static_cast<uint64_t>(sz);
    handle_ = f;
    return true;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (error_out) *error_out = std::strerror(errno);
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0) {
        if (error_out) *error_out = std::strerror(errno);
        ::close(fd);
        return false;
    }
    // Hint to the kernel that we'll stream sequentially during indexing.
    ::posix_fadvise(fd, 0, 0, POSIX_FADV_NORMAL);
    file_size_ = static_cast<uint64_t>(st.st_size);
    fd_ = fd;
    return true;
#endif
}

void FileReader::close() {
#ifdef _WIN32
    if (handle_) {
        std::fclose(static_cast<FILE*>(handle_));
        handle_ = nullptr;
    }
#else
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
#endif
    file_size_ = 0;
}

bool FileReader::is_open() const noexcept {
#ifdef _WIN32
    return handle_ != nullptr;
#else
    return fd_ >= 0;
#endif
}

size_t FileReader::read_at(uint64_t offset, std::span<char> buffer) const {
    if (!is_open() || offset >= file_size_ || buffer.empty()) {
        return 0;
    }

    const size_t to_read = static_cast<size_t>(
        std::min<uint64_t>(buffer.size(), file_size_ - offset));

#ifdef _WIN32
    auto* f = static_cast<FILE*>(handle_);
    if (_fseeki64(f, static_cast<int64_t>(offset), SEEK_SET) != 0) {
        return 0;
    }
    return std::fread(buffer.data(), 1, to_read, f);
#else
    size_t total = 0;
    while (total < to_read) {
        const ssize_t n = ::pread(
            fd_,
            buffer.data() + total,
            to_read - total,
            static_cast<off_t>(offset + total));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        total += static_cast<size_t>(n);
    }
    return total;
#endif
}

std::string FileReader::read_string(uint64_t offset, size_t length) const {
    if (!is_open() || offset >= file_size_ || length == 0) {
        return {};
    }
    const size_t clamped = static_cast<size_t>(
        std::min<uint64_t>(length, file_size_ - offset));
    std::string out(clamped, '\0');
    const size_t got = read_at(offset, std::span<char>(out.data(), out.size()));
    out.resize(got);
    return out;
}

bool FileReader::stream_chunks(
    uint64_t start_offset,
    size_t chunk_size,
    const std::function<bool(std::span<const char>, uint64_t)>& callback) const {
    if (!is_open() || chunk_size == 0) {
        return false;
    }
    std::vector<char> buf(chunk_size);
    uint64_t offset = start_offset;
    while (offset < file_size_) {
        const size_t got = read_at(offset, buf);
        if (got == 0) break;
        if (!callback(std::span<const char>(buf.data(), got), offset)) {
            return false;
        }
        offset += got;
    }
    return true;
}

} // namespace gnss::core
