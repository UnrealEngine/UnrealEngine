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

// Several meshes may share one shader.
struct MeshShaderAssignment {
    n2io::PersistentId meshId;
    n2io::PersistentId shaderId;
};

// Per-unit-id view of `MeshShaderAssignmentUnit`.
template<class TAccess>
class MeshShaderAssignments {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MeshShaderAssignments(const MeshShaderAssignments<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<MeshShaderAssignment, TAccess>> assignments() const;

private:
    template<class>
    friend class MeshShaderAssignments;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MeshShaderAssignments(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MeshShaderAssignments<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MeshShaderAssignments<ReadOnly>;

}  // namespace dna3
