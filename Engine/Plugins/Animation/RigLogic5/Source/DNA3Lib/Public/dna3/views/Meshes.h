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

// Per-unit-id identity table of renderable and proxy meshes, the identity the
// geometry units reference. Names are distinct per LOD (e.g. "head_lod0"),
// so no cross-LOD identity sharing. `flags[slot]` is a dna3::objectFlags
// bitmask: Exported = renders in the final rig, else proxy / calc-only.
template<class TAccess>
class Meshes {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Meshes(const Meshes<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::Mesh;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> flags() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> numVertices() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> numUVs() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> numFaces() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> maxInfluencesPerVertex() const;

private:
    template<class>
    friend class Meshes;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER Meshes(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL Meshes<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Meshes<ReadOnly>;

}  // namespace dna3
