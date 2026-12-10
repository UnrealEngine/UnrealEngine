// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"

#include <tdm/Vec.h>

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id editor-only joint data: RGB `colors` and `radii`, entries keyed
// by the `jointIds` owner column. Either column may be absent (length 0
// beside populated `jointIds`): the chunk authors no colors / radii and
// the editor draws its defaults - never index it by the entry.
template<class TAccess>
class JointVisualMetadata {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    JointVisualMetadata(const JointVisualMetadata<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> jointIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> colors() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> radii() const;

private:
    template<class>
    friend class JointVisualMetadata;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER JointVisualMetadata(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL JointVisualMetadata<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL JointVisualMetadata<ReadOnly>;

}  // namespace dna3
