// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if !defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE) && !defined(TRIO_MMAP_AVAILABLE)

    #include "trio/streams/MemoryMappedFileStreamFallback.h"

    #include "trio/utils/ScopedEnumEx.h"

    #include <pma/ScopedPtr.h>

    #ifdef _MSC_VER
        #pragma warning(push)
        #pragma warning(disable : 4365 4987)
    #endif
    #include <algorithm>
    #include <cstddef>
    #include <cstdint>
    #include <limits>
    #ifdef _MSC_VER
        #pragma warning(pop)
    #endif

namespace trio {

MemoryMappedFileStreamFallback::MemoryMappedFileStreamFallback(const char* path_,
                                                               AccessMode accessMode_,
                                                               MemoryResource* memRes_) :
    stream{pma::makeScoped<FileStream>(path_, accessMode_, OpenMode::Binary, memRes_)},
    memRes{memRes_} {
}

MemoryMappedFileStreamFallback::~MemoryMappedFileStreamFallback() {
    MemoryMappedFileStreamFallback::close();
}

Result MemoryMappedFileStreamFallback::open() {
    return stream->open();
}

Result MemoryMappedFileStreamFallback::close() {
    return stream->close();
}

std::uint64_t MemoryMappedFileStreamFallback::tell() {
    return stream->tell();
}

Result MemoryMappedFileStreamFallback::seek(std::uint64_t position) {
    return stream->seek(position);
}

Result MemoryMappedFileStreamFallback::read(char* destination, std::size_t size) {
    return stream->read(destination, size);
}

Result MemoryMappedFileStreamFallback::read(Writable* destination, std::size_t size) {
    // The stream itself is refused as its own counterpart: the nested transfer would move the position under this one,
    // and the fronted stream judges only its own identity
    if ((destination == nullptr) || (destination == static_cast<Writable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }
    return stream->read(destination, size);
}

Result MemoryMappedFileStreamFallback::write(const char* source, std::size_t size) {
    return stream->write(source, size);
}

Result MemoryMappedFileStreamFallback::write(Readable* source, std::size_t size) {
    if ((source == nullptr) || (source == static_cast<Readable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }
    return stream->write(source, size);
}

Result MemoryMappedFileStreamFallback::flush() {
    return stream->flush();
}

Result MemoryMappedFileStreamFallback::resize(std::uint64_t size) {
    static const char zeros[4096] = {};
    // A zero-length write moves nothing but passes the fronted stream's gate, so a closed or read-only stream is refused
    // as the mapped backends refuse it
    const Result gated = stream->write(zeros, 0ul);
    if ((gated.status == Status::NotOpen) || (gated.status == Status::NotWritable)) {
        return gated;
    }
    if (gated.status != Status::Ok) {
        return Result{Status::ResizeFailed, 0ul};
    }

    // Growing is appending zeros through the fronted stream; shrinking has no portable path through it, so that is refused
    // rather than silently ignored
    const std::uint64_t current = stream->size();
    if (size < current) {
        return Result{Status::ResizeFailed, 0ul};
    }
    if (size == current) {
        return Result{Status::Ok, 0ul};
    }
    // The fronted stream positions through a signed 64-bit offset, the ceiling the mapped backends refuse at too
    if (size > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        return Result{Status::Overflow, 0ul};
    }

    // Like the mapped backends the position survives the resize
    const std::uint64_t position = stream->tell();
    if (stream->seek(current).status != Status::Ok) {
        return Result{Status::ResizeFailed, 0ul};
    }
    for (std::uint64_t remaining = size - current; remaining > 0ul;) {
        const std::size_t chunk = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, sizeof(zeros)));
        if (stream->write(zeros, chunk).status != Status::Ok) {
            // The fronted stream refuses further transfers and seeks until reopened, so a seek back would only replace
            // this verdict; the position stays where the writing stopped
            return Result{Status::ResizeFailed, 0ul};
        }
        remaining -= chunk;
    }
    return Result{(stream->seek(position).status == Status::Ok) ? Status::Ok : Status::ResizeFailed, 0ul};
}

std::uint64_t MemoryMappedFileStreamFallback::size() {
    return stream->size();
}

const char* MemoryMappedFileStreamFallback::mappedData() {
    return nullptr;
}

std::uint64_t MemoryMappedFileStreamFallback::mappedOffset() {
    return 0ul;
}

std::size_t MemoryMappedFileStreamFallback::mappedSize() {
    return 0ul;
}

MemoryResource* MemoryMappedFileStreamFallback::getMemoryResource() {
    return memRes;
}

}  // namespace trio

#endif
