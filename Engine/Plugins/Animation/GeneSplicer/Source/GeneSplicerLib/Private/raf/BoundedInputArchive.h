// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "raf/TypeDefs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <terse/archives/binary/InputArchive.h>
#include <trio/utils/FailurePreservingStreamWrapper.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace raf {

// terse reads each container's declared length and allocates for it before any validation runs, so a crafted stream a
// few bytes long can declare a multi-GB container. Every element occupies at least one byte, so a length larger than
// the stream itself is corruption: boundSize() records the verdict and clamps the container to zero, and read()
// refuses the whole file on it rather than trusting what was deserialized around the clamp; a read that ran out of
// stream is the same corruption one level lower, recorded by the archive itself.
class BoundedInputArchive final : public terse::ExtendableBinaryInputArchive<BoundedInputArchive,
                                                                             trio::FailurePreservingStreamWrapper,
                                                                             std::uint32_t,
                                                                             std::uint32_t,
                                                                             terse::Endianness::Network> {
private:
    using BaseArchive = terse::ExtendableBinaryInputArchive<BoundedInputArchive,
                                                            trio::FailurePreservingStreamWrapper,
                                                            std::uint32_t,
                                                            std::uint32_t,
                                                            terse::Endianness::Network>;
    friend terse::Archive<BoundedInputArchive>;
    friend BaseArchive;

public:
    explicit BoundedInputArchive(trio::FailurePreservingStreamWrapper* stream_) :
        BaseArchive{this, stream_},
        stream{stream_},
        malformed{false} {
    }

    bool isOk() {
        return !malformed && BaseArchive::isOk();
    }

    std::size_t boundSize(std::size_t size) {
        if (size > stream->size()) {
            malformed = true;
            return 0ul;
        }
        return size;
    }

private:
    template<typename T>
    void process(T&& dest) {
        BaseArchive::process(std::forward<T>(dest));
    }

private:
    trio::FailurePreservingStreamWrapper* stream;
    bool malformed;
};

}  // namespace raf
