// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trio/Defs.h"
#include "trio/Stream.h"

#include <cstddef>
#include <cstdint>

namespace trio {

// A BoundedIOStream over another it does not own, forwarding every operation and preserving the first Result whose
// status is not Ok. The archives Terse is handed a stream through discard the Result of every operation, so their caller
// wraps the stream in this and reads the first failure afterwards; being a BoundedIOStream itself, a StreamScope opens
// and closes through it.
class TRIOAPI_TYPE FailurePreservingStreamWrapper : public BoundedIOStream {
public:
    // The wrapped stream is a required object, so a null one is a defect
    TRIOAPI_MEMBER explicit FailurePreservingStreamWrapper(BoundedIOStream* stream_);
    TRIOAPI_MEMBER ~FailurePreservingStreamWrapper() override;

    FailurePreservingStreamWrapper(const FailurePreservingStreamWrapper&) = delete;
    FailurePreservingStreamWrapper& operator=(const FailurePreservingStreamWrapper&) = delete;

    FailurePreservingStreamWrapper(FailurePreservingStreamWrapper&&) = default;
    FailurePreservingStreamWrapper& operator=(FailurePreservingStreamWrapper&&) = default;

    TRIOAPI_MEMBER Result open() override;
    TRIOAPI_MEMBER Result close() override;
    TRIOAPI_MEMBER Result read(char* destination, std::size_t size) override;
    TRIOAPI_MEMBER Result read(Writable* destination, std::size_t size) override;
    TRIOAPI_MEMBER Result write(const char* source, std::size_t size) override;
    TRIOAPI_MEMBER Result write(Readable* source, std::size_t size) override;
    TRIOAPI_MEMBER Result seek(std::uint64_t position) override;
    TRIOAPI_MEMBER std::uint64_t tell() override;
    TRIOAPI_MEMBER std::uint64_t size() override;
    TRIOAPI_MEMBER Result flush() override;

    // The status of the first operation that failed since the last reset; Ok means none has
    TRIOAPI_MEMBER Status failure() const;
    // Clears the remembered failure back to Ok and nothing else: the wrapped stream is not touched
    TRIOAPI_MEMBER void reset();

private:
    Result preserve(Result result);

private:
    BoundedIOStream* stream;
    Status firstFailure;
};

}  // namespace trio
