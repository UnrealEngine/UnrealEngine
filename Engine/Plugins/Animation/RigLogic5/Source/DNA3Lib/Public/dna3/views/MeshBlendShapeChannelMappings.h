// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// A (mesh, blend-shape-channel) usage pair, independent of whether the
// target's delta data exists - a dedicated unit so it survives geometry
// filters that drop `BlendShapeTargetsUnit`.
struct MeshBlendShapeChannelMapping {
    n2io::PersistentId meshId;
    n2io::PersistentId blendShapeChannelId;
};

// Per-unit-id view of `MeshBlendShapeChannelMappingUnit`.
template<class TAccess>
class MeshBlendShapeChannelMappings {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MeshBlendShapeChannelMappings(const MeshBlendShapeChannelMappings<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<MeshBlendShapeChannelMapping, TAccess>> mappings() const;

private:
    template<class>
    friend class MeshBlendShapeChannelMappings;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MeshBlendShapeChannelMappings(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MeshBlendShapeChannelMappings<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MeshBlendShapeChannelMappings<ReadOnly>;

}  // namespace dna3
