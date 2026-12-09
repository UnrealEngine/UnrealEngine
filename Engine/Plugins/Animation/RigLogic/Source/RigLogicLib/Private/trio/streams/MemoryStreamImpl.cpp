// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trio/streams/MemoryStreamImpl.h"

#include <pma/PolyAllocator.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace trio {

namespace {

class MemoryReader : public Readable {
public:
    explicit MemoryReader(const char* source_) :
        source{source_} {
    }

    Result read(char* destination, std::size_t size) override {
        std::memcpy(destination, source, size);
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

class MemoryWriter : public Writable {
public:
    explicit MemoryWriter(char* destination_) :
        destination{destination_} {
    }

    Result write(const char* source, std::size_t size) override {
        std::memcpy(destination, source, size);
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

MemoryStream::~MemoryStream() = default;

MemoryStream* MemoryStream::create(MemoryResource* memRes) {
    return create(0ul, memRes);
}

MemoryStream* MemoryStream::create(std::size_t initialSize, MemoryResource* memRes) {
    pma::PolyAllocator<MemoryStreamImpl> alloc{memRes};
    return alloc.newObject(initialSize, memRes);
}

void MemoryStream::destroy(MemoryStream* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto stream = static_cast<MemoryStreamImpl*>(instance);
    pma::PolyAllocator<MemoryStreamImpl> alloc{stream->getMemoryResource()};
    alloc.deleteObject(stream);
}

MemoryStreamImpl::MemoryStreamImpl(std::size_t initialSize, MemoryResource* memRes_) :
    buffer{initialSize, static_cast<char>(0), memRes_},
    position{},
    memRes{memRes_} {
}

Result MemoryStreamImpl::open() {
    position = 0ul;
    return Result{Status::Ok, 0ul};
}

Result MemoryStreamImpl::close() {
    position = 0ul;
    return Result{Status::Ok, 0ul};
}

std::uint64_t MemoryStreamImpl::tell() {
    return position;
}

Result MemoryStreamImpl::seek(std::uint64_t position_) {
    if (position_ > size()) {
        return Result{Status::OutOfBounds, 0ul};
    }
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    position = static_cast<std::size_t>(position_);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    return Result{Status::Ok, 0ul};
}

Result MemoryStreamImpl::read(char* destination, std::size_t size) {
    if (destination == nullptr) {
        return Result{Status::NullArgument, 0ul};
    }

    MemoryWriter writer{destination};
    return read(&writer, size);
}

Result MemoryStreamImpl::read(Writable* destination, std::size_t size) {
    // The stream itself is refused as its own counterpart: the nested transfer would move the position under this one
    if ((destination == nullptr) || (destination == static_cast<Writable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }

    const std::size_t available = buffer.size() - position;
    const std::size_t bytesToRead = std::min(size, available);
    // A destination may take the bytes in pieces; one that takes nothing, or reports a failure, has stopped consuming
    std::size_t bytesCopied = 0ul;
    Status status = Status::Ok;
    while (bytesCopied != bytesToRead) {
        const std::size_t remaining = bytesToRead - bytesCopied;
        const Result accepted = destination->write(&buffer[position + bytesCopied], remaining);
        // Not trusted beyond what it was handed - an overshoot would put the position past the end of the buffer
        const std::size_t taken = std::min(accepted.bytes, remaining);
        bytesCopied += taken;
        if ((taken == 0ul) || (accepted.status != Status::Ok)) {
            status = Status::CounterpartStalled;
            break;
        }
    }
    position += bytesCopied;
    return Result{status, bytesCopied};
}

Result MemoryStreamImpl::write(const char* source, std::size_t size) {
    if (source == nullptr) {
        return Result{Status::NullArgument, 0ul};
    }

    MemoryReader reader{source};
    return write(&reader, size);
}

Result MemoryStreamImpl::write(Readable* source, std::size_t size) {
    if ((source == nullptr) || (source == static_cast<Readable*>(this))) {
        return Result{Status::NullArgument, 0ul};
    }
    const std::size_t previousSize = buffer.size();
    const std::size_t available = previousSize - position;
    if (available < size) {
        const std::size_t newSize = previousSize + (size - available);
        if (newSize < previousSize) {
            return Result{Status::Overflow, 0ul};
        }
        // Deliberately the whole request: the source reads straight into the buffer, so the room has to exist beforehand.
        // That makes any caller supplied size an allocation of that size, which is documented on the class.
        buffer.resize(newSize);
    }
    // A source may deliver in pieces; one that delivers nothing, or reports a failure, has stopped producing
    std::size_t bytesCopied = 0ul;
    Status status = Status::Ok;
    while (bytesCopied != size) {
        const std::size_t remaining = size - bytesCopied;
        const Result produced = source->read(&buffer[position + bytesCopied], remaining);
        // Not trusted beyond what it was handed - an overshoot would put the position past what the resize made room for
        const std::size_t delivered = std::min(produced.bytes, remaining);
        bytesCopied += delivered;
        if ((delivered == 0ul) || (produced.status != Status::Ok)) {
            status = Status::CounterpartStalled;
            break;
        }
    }
    position += bytesCopied;
    // The source may have produced less than the buffer was grown for - give the untouched tail back rather than let size()
    // and mappedData() report it as payload, but never shrink below what the buffer held on entry
    buffer.resize(std::max(previousSize, position));
    return Result{status, bytesCopied};
}

std::uint64_t MemoryStreamImpl::size() {
    return buffer.size();
}

const char* MemoryStreamImpl::mappedData() {
    return (buffer.empty() ? nullptr : buffer.data());
}

std::uint64_t MemoryStreamImpl::mappedOffset() {
    // The whole buffer is addressable from its first byte, so this is fixed at zero and does not follow the position
    return 0ul;
}

std::size_t MemoryStreamImpl::mappedSize() {
    return buffer.size();
}

MemoryResource* MemoryStreamImpl::getMemoryResource() {
    return memRes;
}

}  // namespace trio
