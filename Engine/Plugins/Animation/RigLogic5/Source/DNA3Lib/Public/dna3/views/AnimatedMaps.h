// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/types/Objects.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id identity table of animated maps: texture channels, each the
// scalar output `AnimatedMapMappings` rows at the same unit id drive, activating
// `textureMapIds()[ord]` over the one mask `textureMaskIds()[ord]` (both null = no
// texture binding).
template<class TAccess>
class AnimatedMaps {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    AnimatedMaps(const AnimatedMaps<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::AnimatedMap;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> textureMapIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> textureMaskIds() const;

private:
    template<class>
    friend class AnimatedMaps;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER AnimatedMaps(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL AnimatedMaps<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL AnimatedMaps<ReadOnly>;

}  // namespace dna3
