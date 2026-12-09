// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"

#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/splicedata/genepool/NeutralMeshPool.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

InputArchiveStream::InputArchiveStream(BoundedIOStream* stream_) :
    stream{stream_},
    valid{stream_ != nullptr} {
}

std::size_t InputArchiveStream::read(char* destination, std::size_t count) {
    std::size_t readCount = 0ul;
    if (valid) {
        const auto position = stream->tell();
        const auto length = stream->size();
        valid = (position <= length) && (count <= length - position);
        if (valid) {
            const trio::Result transferred = stream->read(destination, count);
            readCount = transferred.bytes;
            valid = (transferred.status == trio::Status::Ok) && (readCount == count);
        }
    }
    // Terse byte-swaps the whole destination even after a failed read.
    if (!valid && (count != 0ul)) {
        std::memset(destination, 0, count);
    }
    return readCount;
}

void InputArchiveStream::seek(std::uint64_t position) {
    if (!valid) {
        return;
    }
    if (position > stream->size()) {
        valid = false;
        return;
    }
    valid = (stream->seek(position).status == trio::Status::Ok) && (stream->tell() == position);
}

std::uint64_t InputArchiveStream::tell() {
    return valid ? stream->tell() : 0ul;
}

std::uint64_t InputArchiveStream::size() {
    return valid ? stream->size() : 0ul;
}

bool InputArchiveStream::isOk() const {
    return valid;
}

FilteredInputArchive::FilteredInputArchive(BoundedIOStream* stream_, GenePoolMask mask_, MemoryResource* memRes_) :
    BaseArchive{this, &stream},
    stream{stream_},
    memRes{memRes_},
    mask{mask_},
    malformed{false} {
}

bool FilteredInputArchive::isOk() {
    return !malformed && stream.isOk() && BaseArchive::isOk();
}

std::size_t FilteredInputArchive::boundSize(std::size_t size) {
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    if (!isOk() || (static_cast<std::uint64_t>(size) > stream.size())) {
        malformed = true;
        return 0ul;
    }
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    return size;
}

bool FilteredInputArchive::isMasked(GenePoolMask poolType) {
    return (mask & poolType) != poolType;
}

void FilteredInputArchive::process(GenePoolImpl::MetaData& dest) {
    // The effective mask is the intersection of what the blob carries and what the caller asked for, and it is what
    // the pool records: the section filters below and isValid()'s section-presence checks both run against it.
    BaseArchive::process(dest);
    dest.genePoolMask = dest.genePoolMask & mask;
    mask = dest.genePoolMask;
}

void FilteredInputArchive::process(NeutralMeshPool& dest) {
    if (isMasked(GenePoolMask::NeutralMeshes)) {
        return;
    }
    BaseArchive::process(dest);
}

void FilteredInputArchive::process(BlendShapePool& dest) {
    if (isMasked(GenePoolMask::BlendShapes)) {
        return;
    }
    BaseArchive::process(dest);
}

void FilteredInputArchive::process(NeutralJointPool& dest) {
    if (isMasked(GenePoolMask::NeutralJoints)) {
        return;
    }
    BaseArchive::process(dest);
}

void FilteredInputArchive::process(SkinWeightPool& dest) {
    if (isMasked(GenePoolMask::SkinWeights)) {
        return;
    }
    BaseArchive::process(dest);
}

void FilteredInputArchive::process(JointBehaviorPool& dest) {
    if (isMasked(GenePoolMask::JointBehavior)) {
        // Every other section is followed by a section proxy that seeks past it. This is the last one, followed only
        // by the end-of-file signature, so skipping it has to land the stream on that signature itself.
        constexpr std::uint64_t eofSize = sizeof(Signature<3>::SignatureValueType);
        if (stream.size() >= eofSize) {
            stream.seek(stream.size() - eofSize);
        }
        return;
    }
    BaseArchive::process(dest);
}

}  // namespace gs4
