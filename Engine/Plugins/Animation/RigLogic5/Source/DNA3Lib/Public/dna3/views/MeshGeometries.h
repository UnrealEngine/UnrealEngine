// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/MeshGeometryProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct MeshGeometry;

// Per-unit-id view of `MeshGeometryUnit`: one entry per mesh, keyed by
// `meshId` into `Meshes` at the same unit id.
template<class TAccess>
class MeshGeometries {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MeshGeometries(const MeshGeometries<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<MeshGeometry, TAccess>>> geometries() const;

private:
    template<class>
    friend class MeshGeometries;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MeshGeometries(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MeshGeometries<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MeshGeometries<ReadOnly>;

}  // namespace dna3
