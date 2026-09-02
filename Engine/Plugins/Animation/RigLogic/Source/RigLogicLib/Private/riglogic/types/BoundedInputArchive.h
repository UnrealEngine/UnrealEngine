// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/types/Aliases.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <terse/Archive.h>
#include <terse/archives/binary/InputArchive.h>

#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rl4 {

// A binary input archive that checks every deserialized container length against the stream size before
// allocating. A length larger than the stream is treated as corruption: boundSize() returns 0 and sets the
// malformed flag, so a truncated or tampered snapshot fails cleanly (isOk() == false) instead of trying a
// huge allocation. dna::FilteredBinaryInputArchive already does this on the DNA load path; this extends the
// same check to the dump()/restore() snapshot path.
class BoundedInputArchive : public terse::ExtendableBinaryInputArchive<BoundedInputArchive,
                                                                       BoundedIOStream,
                                                                       std::uint32_t,
                                                                       std::uint32_t,
                                                                       terse::Endianness::Network> {
private:
    using BaseArchive = terse::ExtendableBinaryInputArchive<BoundedInputArchive,
                                                            BoundedIOStream,
                                                            std::uint32_t,
                                                            std::uint32_t,
                                                            terse::Endianness::Network>;
    friend terse::Archive<BoundedInputArchive>;
    friend BaseArchive;

public:
    explicit BoundedInputArchive(BoundedIOStream* stream_) :
        BaseArchive{this, stream_},
        stream{stream_},
        malformed{false} {
    }

    bool isOk() {
        return !malformed;
    }

    std::size_t boundSize(std::size_t size) {
        if (size > stream->size()) {
            malformed = true;
            return 0ul;
        }
        return size;
    }

private:
    BoundedIOStream* stream;
    bool malformed;
};

}  // namespace rl4
