// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef TRIO_WINDOWS_FILE_MAPPING_AVAILABLE

    #include "trio/streams/MemoryMappedFileStreamWindows.h"

    #include "trio/utils/NativeString.h"
    #include "trio/utils/ScopedEnumEx.h"

    #include <pma/PolyAllocator.h>

    #ifdef _MSC_VER
        #pragma warning(push)
        #pragma warning(disable : 4365 4987)
    #endif
    #include <algorithm>
    #include <cassert>
    #include <cstddef>
    #include <cstdint>
    #include <cstring>
    #include <limits>
    #include <type_traits>
    #ifdef _MSC_VER
        #pragma warning(pop)
    #endif

namespace trio {

namespace {

constexpr std::size_t minViewSizeWindows = 65536ul;

inline std::uint64_t getFileSizeWindows(const NativeCharacter* path) {
    WIN32_FILE_ATTRIBUTE_DATA w32fad;
    // A directory may report a size on some file systems, but is not openable as a stream, so it counts as missing here
    if ((GetFileAttributesEx(path, GetFileExInfoStandard, &w32fad) == 0) ||
        ((w32fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)) {
        return 0ul;
    }
    ULARGE_INTEGER size;
    size.HighPart = w32fad.nFileSizeHigh;
    size.LowPart = w32fad.nFileSizeLow;
    return static_cast<std::uint64_t>(size.QuadPart);
}

inline std::uint64_t getPageSizeWindows() {
    SYSTEM_INFO SystemInfo;
    GetSystemInfo(&SystemInfo);
    return SystemInfo.dwAllocationGranularity;
}

inline std::uint64_t alignOffsetWindows(std::uint64_t offset) {
    const std::uint64_t pageSize = getPageSizeWindows();
    return offset / pageSize * pageSize;
}

class MemoryReaderWindows : public Readable {
public:
    explicit MemoryReaderWindows(const char* source_) :
        source{source_} {
    }

    Result read(char* destination, std::size_t size) override {
        CopyMemory(destination, source, size);
        source += size;
        return Result{Status::Ok, size};
    }

    Result read(Writable* destination, std::size_t size) override {
        const Result accepted = destination->write(source, size);
        source += accepted.bytes;
        return accepted;
    }

private:
    const char* source;
};

class MemoryWriterWindows : public Writable {
public:
    explicit MemoryWriterWindows(char* destination_) :
        destination{destination_} {
    }

    Result write(const char* source, std::size_t size) override {
        CopyMemory(destination, source, size);
        destination += size;
        return Result{Status::Ok, size};
    }

    Result write(Readable* source, std::size_t size) override {
        const Result produced = source->read(destination, size);
        destination += produced.bytes;
        return produced;
    }

private:
    char* destination;
};

}  // namespace

MemoryMappedFileStreamWindows::MemoryMappedFileStreamWindows(const char* path_, AccessMode accessMode_, MemoryResource* memRes_) :
    filePath{NativeStringConverter::from(path_, memRes_)},
    fileAccessMode{accessMode_},
    memRes{memRes_},
    file{INVALID_HANDLE_VALUE},
    mapping{nullptr},
    mapped{nullptr},
    position{},
    fileSize{getFileSizeWindows(filePath.c_str())},
    viewOffset{},
    viewSize{},
    dirty{false} {
}

MemoryMappedFileStreamWindows::~MemoryMappedFileStreamWindows() {
    MemoryMappedFileStreamWindows::close();
}

const char* MemoryMappedFileStreamWindows::mappedData() {
    return static_cast<const char*>(mapped);
}

std::uint64_t MemoryMappedFileStreamWindows::mappedOffset() {
    return (mapped == nullptr ? 0ul : viewOffset);
}

std::size_t MemoryMappedFileStreamWindows::mappedSize() {
    return (mapped == nullptr ? 0ul : viewSize);
}

MemoryResource* MemoryMappedFileStreamWindows::getMemoryResource() {
    return memRes;
}

std::uint64_t MemoryMappedFileStreamWindows::size() {
    return fileSize;
}

Result MemoryMappedFileStreamWindows::open() {
    if (file != INVALID_HANDLE_VALUE) {
        return Result{Status::AlreadyOpen, 0ul};
    }

    openFile();
    if (file == INVALID_HANDLE_VALUE) {
        return Result{Status::OpenFailed, 0ul};
    }

    // Retrieve file size
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) == 0) {
        fileSize = 0ul;
        closeFile();
        return Result{Status::OpenFailed, 0ul};
    }

    fileSize = static_cast<std::uint64_t>(size.QuadPart);

    // Write-only truncates like FileStream ("w"); done here, before any view exists, so resizeFile has nothing to unmap
    if ((fileAccessMode == AccessMode::Write) && (fileSize != 0ul) && (resizeFile(0ul).status != Status::Ok)) {
        closeFile();
        return Result{Status::OpenFailed, 0ul};
    }

    // close() leaves the position behind, so reset it here - above the empty file return below, which would otherwise skip it
    position = 0ul;
    dirty = false;

    // Mapping of 0-length files is delayed until the file is resized to a non-zero size.
    if (fileSize == 0ul) {
        return Result{Status::Ok, 0ul};
    }

    // Create file mapping
    mapFile(0ul, fileSize);
    if (mapped == nullptr) {
        unmapFile();
        closeFile();
        // The file size stays as read above - size() reports the file, not the view, so a failed mapping does not clear it
        return Result{Status::OpenFailed, 0ul};
    }
    return Result{Status::Ok, 0ul};
}

Result MemoryMappedFileStreamWindows::close() {
    const Result flushed = flush();
    unmapFile();
    closeFile();
    return flushed;
}

std::uint64_t MemoryMappedFileStreamWindows::tell() {
    return position;
}

Result MemoryMappedFileStreamWindows::seek(std::uint64_t position_) {
    if (file == INVALID_HANDLE_VALUE) {
        return Result{Status::NotOpen, 0ul};
    }
    if (position_ > size()) {
        return Result{Status::OutOfBounds, 0ul};
    }

    // The position cannot be committed before the view it leaves is flushed and unmapped, or read()/write() index outside it
    const bool leavingView = (position_ < viewOffset) || (position_ >= (viewOffset + viewSize));
    if (leavingView) {
        // Only a dirty view has anything to write back, and flushing a clean one could turn a good seek into FlushFailed
        if (dirty) {
            const Result flushed = flush();
            if (flushed.status != Status::Ok) {
                // The lost writes matter more than the seek, which is not made: the position stays put
                return flushed;
            }
        }
        unmapFile();
    }

    // Nothing left to map at end of file - a later write remaps once it has resized. The position is committed only once
    // the view at it exists, so a refused seek leaves it where it was (the old view is gone either way).
    if (leavingView && (position_ < fileSize)) {
        mapFile(position_, fileSize - position_);
        if (mapped == nullptr) {
            return Result{Status::SeekFailed, 0ul};
        }
    }
    position = position_;
    return Result{Status::Ok, 0ul};
}

Result MemoryMappedFileStreamWindows::read(char* destination, std::size_t size) {
    if (destination == nullptr) {
        return Result{Status::NullArgument, 0ul};
    }

    MemoryWriterWindows writer{destination};
    return read(&writer, size);
}

Result MemoryMappedFileStreamWindows::read(Writable* destination, std::size_t size) {
    // The stream itself is refused as its own counterpart: the nested transfer would move the position under this one
    if ((destination == nullptr) || (destination == static_cast<Writable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }
    if (file == INVALID_HANDLE_VALUE) {
        return Result{Status::NotOpen, 0ul};
    }
    if (!contains(fileAccessMode, AccessMode::Read)) {
        return Result{Status::NotReadable, 0ul};
    }

    if (mapped == nullptr) {
        // At or past the end of the file there is simply nothing to yield; anywhere earlier a missing view means a failed map
        return Result{(position >= fileSize) ? Status::Ok : Status::ReadFailed, 0ul};
    }

    const std::uint64_t bytesAvailable = fileSize - position;
    const std::size_t bytesToRead = static_cast<std::size_t>(std::min(static_cast<std::uint64_t>(size), bytesAvailable));
    std::size_t bytesRead = 0ul;
    Status status = Status::Ok;

    while (bytesRead != bytesToRead) {
        const std::size_t bytesRemaining = bytesToRead - bytesRead;
        std::size_t viewPosition = static_cast<std::size_t>(position - viewOffset);
        std::size_t bytesReadable = static_cast<std::size_t>(viewSize - viewPosition);
        // If the view is exhausted during reading, remap a new view till the end of file if possible,
        // starting at the current position
        if (bytesReadable == 0ul) {
            // Only a dirty view has anything to write back, and flushing a clean one could report FlushFailed out of a read
            if (dirty) {
                const Result flushed = flush();
                if (flushed.status != Status::Ok) {
                    status = flushed.status;
                    break;
                }
            }
            unmapFile();
            mapFile(position, fileSize - position);
            if (mapped == nullptr) {
                status = Status::ReadFailed;
                break;
            }
            viewPosition = static_cast<std::size_t>(position - viewOffset);
            bytesReadable = static_cast<std::size_t>(viewSize - viewPosition);
        }

        const std::size_t chunkSize = std::min(bytesRemaining, bytesReadable);
        const Result accepted = destination->write(static_cast<char*>(mapped) + viewPosition, chunkSize);
        // Not trusted beyond what it was handed - the loop ends on an exact match, so an overshoot would never terminate
        const std::size_t chunkCopied = std::min(accepted.bytes, chunkSize);
        bytesRead += chunkCopied;
        position += chunkCopied;
        // A destination that takes nothing, or reports a failure, has stopped consuming
        if ((chunkCopied == 0ul) || (accepted.status != Status::Ok)) {
            status = Status::CounterpartStalled;
            break;
        }
    }

    return Result{status, bytesRead};
}

Result MemoryMappedFileStreamWindows::write(const char* source, std::size_t size) {
    if (source == nullptr) {
        return Result{Status::NullArgument, 0ul};
    }

    MemoryReaderWindows reader{source};
    return write(&reader, size);
}

Result MemoryMappedFileStreamWindows::write(Readable* source, std::size_t size) {
    if ((source == nullptr) || (source == static_cast<Readable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }
    if (file == INVALID_HANDLE_VALUE) {
        return Result{Status::NotOpen, 0ul};
    }
    if (!contains(fileAccessMode, AccessMode::Write)) {
        return Result{Status::NotWritable, 0ul};
    }

    // At or past the end there is no view yet but the resize below maps one in; earlier a missing view means a failed map
    if ((mapped == nullptr) && (position < fileSize)) {
        return Result{Status::WriteFailed, 0ul};
    }

    if (size == 0ul) {
        return Result{Status::Ok, 0ul};
    }

    // Wrapped round, the end position would read as a small request and the loop would overrun both the source and the file
    const std::uint64_t endPosition = position + size;
    if (endPosition < position) {
        return Result{Status::Overflow, 0ul};
    }

    if (endPosition > fileSize) {
        // A grown file is mapped again at the position, so a successful resize leaves a view to write into
        const Result grown = resize(endPosition);
        if (grown.status != Status::Ok) {
            return grown;
        }
    }

    std::size_t bytesWritten = 0ul;
    Status status = Status::Ok;

    while (bytesWritten != size) {
        const std::size_t bytesRemaining = size - bytesWritten;
        std::size_t viewPosition = static_cast<std::size_t>(position - viewOffset);
        std::size_t bytesWritable = static_cast<std::size_t>(viewSize - viewPosition);
        // If the view is exhausted during writing, remap a new view till the end of file if possible,
        // starting at the current position
        if (bytesWritable == 0ul) {
            // Only a dirty view has anything to write back, and dirty is set per chunk below so this sees the writes just made
            if (dirty) {
                const Result flushed = flush();
                if (flushed.status != Status::Ok) {
                    status = flushed.status;
                    break;
                }
            }
            unmapFile();
            mapFile(position, fileSize - position);
            if (mapped == nullptr) {
                status = Status::WriteFailed;
                break;
            }
            viewPosition = static_cast<std::size_t>(position - viewOffset);
            bytesWritable = static_cast<std::size_t>(viewSize - viewPosition);
        }

        const std::size_t chunkSize = std::min(bytesRemaining, bytesWritable);
        const Result produced = source->read(static_cast<char*>(mapped) + viewPosition, chunkSize);
        // Not trusted beyond what it was handed - the loop ends on an exact match, so an overshoot would never terminate
        const std::size_t chunkCopied = std::min(produced.bytes, chunkSize);
        bytesWritten += chunkCopied;
        position += chunkCopied;
        // Per chunk, so the rotation above sees the writes made so far - only a successful flush() clears it again
        dirty = (dirty || (chunkCopied != 0ul));
        // A source that delivers nothing, or reports a failure, has stopped producing
        if ((chunkCopied == 0ul) || (produced.status != Status::Ok)) {
            status = Status::CounterpartStalled;
            break;
        }
    }

    return Result{status, bytesWritten};
}

Result MemoryMappedFileStreamWindows::flush() {
    if ((mapped != nullptr) && (fileAccessMode != AccessMode::Read) && !FlushViewOfFile(mapped, 0ul)) {
        return Result{Status::FlushFailed, 0ul};
    }
    dirty = false;
    return Result{Status::Ok, 0ul};
}

Result MemoryMappedFileStreamWindows::resize(std::uint64_t size) {
    if (file == INVALID_HANDLE_VALUE) {
        return Result{Status::NotOpen, 0ul};
    }
    if (fileAccessMode == AccessMode::Read) {
        return Result{Status::NotWritable, 0ul};
    }
    // Pure arithmetic, so refused before the view is given up: a size the platform cannot address costs nothing
    if (size > static_cast<std::uint64_t>(std::numeric_limits<LONGLONG>::max())) {
        return Result{Status::Overflow, 0ul};
    }

    const Result flushed = flush();
    if (flushed.status != Status::Ok) {
        return flushed;
    }

    unmapFile();
    // A refused or failed resize leaves the file as it was, so a view is mapped again below and the stream stays usable;
    // like any remap it invalidates earlier mappedData pointers
    const Result resized = resizeFile(size);

    // Truncating below the position would strand it past the end of the file - follow the file down, as a seek would have to
    position = std::min(position, fileSize);

    // Truncated down to the position - as in seek, a later write remaps once it has grown the file again
    if (position < fileSize) {
        mapFile(position, fileSize - position);
        if (mapped == nullptr) {
            return (resized.status == Status::Ok ? Result{Status::ResizeFailed, 0ul} : resized);
        }
    }
    return resized;
}

void MemoryMappedFileStreamWindows::openFile() {
    DWORD access{GENERIC_READ};
    access |= (contains(fileAccessMode, AccessMode::Write) ? GENERIC_WRITE : access);

    // A reader shares as FileStream does (_SH_DENYNO: other handles may read and write the file alongside it, none may delete
    // it). A writer keeps the file to itself: it resizes through the size it read at open, so SetEndOfFile from a size another
    // handle has since changed would truncate that handle's writes, and another handle's view would refuse it
    const DWORD sharing = static_cast<DWORD>(fileAccessMode == AccessMode::Read ? (FILE_SHARE_READ | FILE_SHARE_WRITE) : 0);

    // Non-existing files are created unless in read-only mode. Write-only truncates in open() rather than through
    // CREATE_ALWAYS, which refuses existing hidden or system files (as fopen("w") does on this runtime); here they are
    // truncated like any other file
    DWORD creationDisposition{};
    if (fileAccessMode == AccessMode::Read) {
        creationDisposition = static_cast<DWORD>(OPEN_EXISTING);
    } else {
        creationDisposition = static_cast<DWORD>(OPEN_ALWAYS);
    }

    file = CreateFile(filePath.c_str(), access, sharing, nullptr, creationDisposition, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void MemoryMappedFileStreamWindows::closeFile() {
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
    }
}

void MemoryMappedFileStreamWindows::mapFile(std::uint64_t offset, std::uint64_t size) {
    // Create file mapping
    const auto protect = static_cast<DWORD>(contains(fileAccessMode, AccessMode::Write) ? PAGE_READWRITE : PAGE_READONLY);
    mapping = CreateFileMapping(file, nullptr, protect, 0u, 0u, nullptr);
    if (mapping == nullptr) {
        return;
    }

    // Map a view of the file mapping into the address space
    DWORD desiredAccess{};
    desiredAccess |= (contains(fileAccessMode, AccessMode::Write) ? FILE_MAP_WRITE : desiredAccess);
    desiredAccess |= (contains(fileAccessMode, AccessMode::Read) ? FILE_MAP_READ : desiredAccess);

    ULARGE_INTEGER alignedOffset{};
    alignedOffset.QuadPart = static_cast<decltype(alignedOffset.QuadPart)>(alignOffsetWindows(offset));

    // Make sure size does not exceed system limits
    std::size_t safeSize =
        static_cast<std::size_t>(std::min(static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()), size));
    // Increase to-be-mapped size by the difference caused by alignment (guard against wrap-around on overflow)
    safeSize = std::max(static_cast<std::size_t>(safeSize + (offset - alignedOffset.QuadPart)), safeSize);

    // Try mapping requested size, but if it fails keep repeating by halving the view size each time (e.g. if not enough VA space)
    std::size_t nextSize = safeSize;
    do {
        safeSize = nextSize;
        mapped = MapViewOfFile(mapping, desiredAccess, alignedOffset.HighPart, alignedOffset.LowPart, safeSize);
        if (mapped != nullptr) {
            break;
        }
        nextSize = safeSize / 2ul;
    } while (nextSize >= minViewSizeWindows);

    if (mapped == nullptr) {
        // No view, so the mapping object is of no further use - released here, as callers only ever test mapped and would
        // otherwise leave a kernel handle open for as long as the stream lives
        CloseHandle(mapping);
        mapping = nullptr;
        return;
    }

    viewOffset = alignedOffset.QuadPart;
    viewSize = safeSize;
    // The halving stops at minViewSizeWindows, never below the alignment granularity, so offset is inside even a reduced view
    assert((viewOffset <= offset) && ((offset - viewOffset) < viewSize));
}

void MemoryMappedFileStreamWindows::unmapFile() {
    // Not a returned verdict: this also runs from the destructor and on every view rotation, and both calls can only fail on
    // an address or handle this class never mapped - a bug rather than a runtime condition, so asserted.
    if (mapped != nullptr) {
        const BOOL unmapped = UnmapViewOfFile(mapped);
        assert(unmapped != 0);
        static_cast<void>(unmapped);
        mapped = nullptr;
    }

    if (mapping != nullptr) {
        const BOOL closed = CloseHandle(mapping);
        assert(closed != 0);
        static_cast<void>(closed);
        mapping = nullptr;
    }

    viewOffset = 0ul;
    viewSize = 0ul;
}

Result MemoryMappedFileStreamWindows::resizeFile(std::uint64_t size) {
    // Seek to the new size
    LARGE_INTEGER moveBy{};
    moveBy.QuadPart = static_cast<decltype(moveBy.QuadPart)>(size);
    if (SetFilePointerEx(file, moveBy, nullptr, FILE_BEGIN) == 0) {
        return Result{Status::ResizeFailed, 0ul};
    }

    // Resize the file to its current position
    if (SetEndOfFile(file) == 0) {
        return Result{Status::ResizeFailed, 0ul};
    }

    fileSize = size;
    return Result{Status::Ok, 0ul};
}

}  // namespace trio

#endif  // TRIO_WINDOWS_FILE_MAPPING_AVAILABLE
