// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/MeshSymmetryProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct MeshSymmetry;

// Per-unit-id view of `MeshSymmetryUnit`, one entry per mesh. Editor data;
// invariant `vertexPairings[vertexPairings[v]] == v`.
template<class TAccess>
class MeshSymmetries {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MeshSymmetries(const MeshSymmetries<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<MeshSymmetry, TAccess>>> symmetries() const;

private:
    template<class>
    friend class MeshSymmetries;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MeshSymmetries(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MeshSymmetries<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MeshSymmetries<ReadOnly>;

}  // namespace dna3
