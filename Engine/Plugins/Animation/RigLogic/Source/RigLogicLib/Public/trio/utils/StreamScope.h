// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trio/Stream.h"

#include <utility>

namespace trio {

// Opens on construction and closes on destruction; the open verdict is kept, as a constructor cannot return it. A stream
// that was already open is not this scope's to close, so an AlreadyOpen verdict leaves it open.
class StreamScope {
public:
    explicit StreamScope(Controllable* stream_) :
        stream{stream_},
        opened{stream->open()} {
    }

    ~StreamScope() {
        if ((stream != nullptr) && (opened.status != Status::AlreadyOpen)) {
            stream->close();
        }
    }

    StreamScope(const StreamScope&) = delete;
    StreamScope& operator=(const StreamScope&) = delete;

    StreamScope(StreamScope&& rhs) noexcept :
        stream{nullptr},
        opened{rhs.opened} {
        std::swap(stream, rhs.stream);
    }

    StreamScope& operator=(StreamScope&& rhs) noexcept {
        std::swap(stream, rhs.stream);
        std::swap(opened, rhs.opened);
        return *this;
    }

    Result status() const {
        return opened;
    }

private:
    Controllable* stream;
    Result opened;
};

}  // namespace trio
