// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trio/Defs.h"

#include <cstddef>
#include <cstdint>

namespace trio {

/**
    @brief Verdict of one stream operation.
    @note
        Ok is the only success. The rest name the outcome, and each is produced by at least one stream; which ones an
        operation can return is stated at that operation, and a stream that cannot meet a request (a write on a read-only
        stream, a resize of a read-only mapping) returns the outcome that says so rather than silently doing nothing.
*/
enum class Status : std::uint8_t {
    Ok,
    // open on a stream that is already open
    AlreadyOpen,
    // the backing file could not be opened, sized, truncated or mapped
    OpenFailed,
    // a transfer, seek or resize on a stream that is not open
    NotOpen,
    // a read on a stream opened without AccessMode::Read
    NotReadable,
    // a write or resize on a stream opened without AccessMode::Write
    NotWritable,
    // a null buffer or stream, or the stream itself, was passed as the counterpart of a transfer
    NullArgument,
    // a seek past the end of the stream
    OutOfBounds,
    // the request's end position or grown buffer size would wrap, or a file size exceeds the platform's range
    Overflow,
    // the operating system refused the read or the positioning before it, or an earlier failure left the stream without
    // a readable view
    ReadFailed,
    // the operating system wrote less than requested or refused the positioning before it, or an earlier failure left
    // the stream without a writable view
    WriteFailed,
    // the operating system refused to position the stream or to map the view at the new position
    SeekFailed,
    // buffered output or a dirty view could not be written back
    FlushFailed,
    // the file could not be set to the requested size, or the view could not be mapped again afterwards
    ResizeFailed,
    // the counterpart of a transfer accepted or delivered nothing, or reported a failure of its own, so the transfer
    // stopped with what had moved
    CounterpartStalled
};

/**
    @brief Name of a Status enumerator, for diagnostics.
*/
TRIOAPI const char* statusName(Status status);

/**
    @brief Verdict of one operation together with the number of bytes it moved before reaching that verdict.
    @note
        Every fallible operation returns one, so a caller reads a single shape: the transfers count what they moved, and
        the operations that move no bytes (open, close, seek, flush, resize) report 0.
*/
struct Result {
    Status status;
    std::size_t bytes;

    Result() :
        status{Status::Ok},
        bytes{0ul} {
    }

    Result(Status status_, std::size_t bytes_) :
        status{status_},
        bytes{bytes_} {
    }

    explicit operator bool() const {
        return status == Status::Ok;
    }
};

// The byte count of a Result, which a transfer's consumer reaches by an unqualified call that argument-dependent lookup
// resolves here
inline std::size_t bytesOf(const Result& result) noexcept {
    return result.bytes;
}

}  // namespace trio
