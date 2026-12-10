// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trio/utils/FailurePreservingStreamWrapper.h"

#include <cassert>

namespace trio {

FailurePreservingStreamWrapper::FailurePreservingStreamWrapper(BoundedIOStream* stream_) :
    stream{stream_},
    firstFailure{Status::Ok} {
    assert(stream != nullptr);
}

FailurePreservingStreamWrapper::~FailurePreservingStreamWrapper() = default;

Result FailurePreservingStreamWrapper::open() {
    return preserve(stream->open());
}

Result FailurePreservingStreamWrapper::close() {
    return preserve(stream->close());
}

Result FailurePreservingStreamWrapper::read(char* destination, std::size_t size) {
    return preserve(stream->read(destination, size));
}

Result FailurePreservingStreamWrapper::read(Writable* destination, std::size_t size) {
    return preserve(stream->read(destination, size));
}

Result FailurePreservingStreamWrapper::write(const char* source, std::size_t size) {
    return preserve(stream->write(source, size));
}

Result FailurePreservingStreamWrapper::write(Readable* source, std::size_t size) {
    return preserve(stream->write(source, size));
}

Result FailurePreservingStreamWrapper::seek(std::uint64_t position) {
    return preserve(stream->seek(position));
}

std::uint64_t FailurePreservingStreamWrapper::tell() {
    return stream->tell();
}

std::uint64_t FailurePreservingStreamWrapper::size() {
    return stream->size();
}

Result FailurePreservingStreamWrapper::flush() {
    return preserve(stream->flush());
}

Status FailurePreservingStreamWrapper::failure() const {
    return firstFailure;
}

void FailurePreservingStreamWrapper::reset() {
    firstFailure = Status::Ok;
}

Result FailurePreservingStreamWrapper::preserve(Result result) {
    if (firstFailure != Status::Ok) {
        return result;
    }
    firstFailure = result.status;
    return result;
}

}  // namespace trio
