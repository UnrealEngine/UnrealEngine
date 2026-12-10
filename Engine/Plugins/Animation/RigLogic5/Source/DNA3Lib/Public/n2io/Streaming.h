// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

// Streaming-side async I/O primitives. n2io stays threading-API agnostic:
// it never spawns threads, allocates synchronization primitives or assumes
// a memory model - callers wire their own primitives through the function
// pointer trampolines below.

namespace n2io {

// Non-owning view over a caller-controlled cancellation flag; default-
// constructed = never cancelled. `isCancelled()` is racy by design: after
// the flag trips, a source that honours the token reports Status::Cancelled
// for reads still in flight, while a read that completed first - or a
// source that ignores the token - still reports Done or Failed; callers
// handle all three after a trip.
struct CancelToken {
    using IsCancelledFn = bool (*)(void* userData);

    IsCancelledFn isCancelledFn;
    void* userData;

    constexpr CancelToken() :
        isCancelledFn(nullptr),
        userData(nullptr) {
    }
    constexpr CancelToken(IsCancelledFn isCancelledFn_, void* userData_) :
        isCancelledFn(isCancelledFn_),
        userData(userData_) {
    }

    bool isCancelled() const {
        return isCancelledFn != nullptr && isCancelledFn(userData);
    }
};

// Result of one RangedByteSource read.
struct ReadResult {
    enum class Status : std::uint8_t {
        Done,       // bytesRead == requested size; the source wrote every byte of dst.
        Cancelled,  // CancelToken tripped; dst contents undefined.
        Failed      // Source-level error (I/O fault, EOF mid-request, etc.).
    };
    // Default (Failed, 0) so a forgotten assignment never reads indeterminate.
    Status status;
    std::size_t bytesRead;

    constexpr ReadResult() :
        status(Status::Failed),
        bytesRead(0u) {
    }
    constexpr ReadResult(Status s, std::size_t n) :
        status(s),
        bytesRead(n) {
    }
};

// Read completion callback. userData is opaque to n2io.
using ReadCallback = void (*)(void* userData, ReadResult result);

// Trampoline for an external lock primitive; default-constructed `Mutex{}`
// is the no-synchronization sentinel.
//
// CONTRACT: a `RangedByteSource` that may fire a callback on a thread other
// than the one owning the image when it fires REQUIRES a real lock - under
// `Mutex{}` its completion and the owning thread write one index entry
// unserialized, undefined behavior - and an inline-completing source leaves
// it default-constructed. Under `Mutex{}` an image changes owning thread
// with no read in flight, or with its source firing callbacks only on the
// thread owning it then. The primitive is never re-acquired by the same
// thread while held, so it need not be recursive. A `cb` the source fires
// on another thread initialises, fetches, evicts, releases and destroys
// nothing, and reads the image as any reader does.
struct Mutex {
    using LockFn = void (*)(void* userData);
    using UnlockFn = void (*)(void* userData);

    LockFn lock = nullptr;
    UnlockFn unlock = nullptr;
    void* userData = nullptr;
};

// Random-access byte source driven by StreamingImage. Synchronous sources
// fire the callback inline before readAsync returns; asynchronous ones
// later, possibly on another thread. The source MUST call `cb` exactly
// once: a second call for one read is undefined behavior - the image may
// take it for a later read of the same unit and publish that unit while
// the later read still writes it. `destination` is the unit's own memory
// in the image, which neither moves nor is released until the callback,
// and the source writes it with no lock held; `userData` is opaque.
N2IO_IGNORE_WEAK_VTABLES_PUSH
class RangedByteSource {
public:
    virtual ~RangedByteSource() = default;

    virtual void readAsync(std::uint64_t offset,
                           char* destination,
                           std::size_t numBytes,
                           ReadCallback cb,
                           void* userData,
                           CancelToken token) = 0;

    virtual std::uint64_t size() const = 0;
};
N2IO_IGNORE_WEAK_VTABLES_POP

}  // namespace n2io
