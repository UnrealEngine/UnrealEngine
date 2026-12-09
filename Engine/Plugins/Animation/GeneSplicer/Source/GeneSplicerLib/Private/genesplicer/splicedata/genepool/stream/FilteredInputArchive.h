// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/GenePoolMask.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"

#include <terse/archives/binary/InputArchive.h>

#include <cstddef>
#include <cstdint>

namespace gs4 {

// Terse records a short read but discards the seek verdict; keep both sticky across section jumps.
class InputArchiveStream {
public:
    explicit InputArchiveStream(BoundedIOStream* stream_);
    std::size_t read(char* destination, std::size_t size);
    void seek(std::uint64_t position);
    std::uint64_t tell();
    std::uint64_t size();
    bool isOk() const;

private:
    BoundedIOStream* stream;
    bool valid;
};

class FilteredInputArchive final : public terse::ExtendableBinaryInputArchive<FilteredInputArchive,
                                                                              InputArchiveStream,
                                                                              std::uint64_t,
                                                                              std::uint64_t,
                                                                              terse::Endianness::Network> {
private:
    using BaseArchive = terse::ExtendableBinaryInputArchive<FilteredInputArchive,
                                                            InputArchiveStream,
                                                            std::uint64_t,
                                                            std::uint64_t,
                                                            terse::Endianness::Network>;
    friend Archive<FilteredInputArchive>;

public:
    FilteredInputArchive(BoundedIOStream* stream_, GenePoolMask mask_, MemoryResource* memRes_);

    bool isOk();
    // Container sizes are read straight from the stream, so a crafted blob can declare a length that allocates
    // gigabytes before any structural validation runs. Every element occupies at least one byte, so a count exceeding
    // the stream length is necessarily malformed.
    std::size_t boundSize(std::size_t size);

private:
    bool isMasked(GenePoolMask poolType);
    void process(GenePoolImpl::MetaData& dest);
    void process(NeutralMeshPool& dest);
    void process(BlendShapePool& dest);
    void process(NeutralJointPool& dest);
    void process(SkinWeightPool& dest);
    void process(JointBehaviorPool& dest);

    template<typename... Args>
    void process(Args&&... args) {
        BaseArchive::process(std::forward<Args>(args)...);
    }

private:
    InputArchiveStream stream;
    MemoryResource* memRes;
    GenePoolMask mask;
    bool malformed;
};

}  // namespace gs4
