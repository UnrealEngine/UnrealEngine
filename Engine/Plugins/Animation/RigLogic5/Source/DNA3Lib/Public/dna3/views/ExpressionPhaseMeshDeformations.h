// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// (phase, mesh, deformation type) join-table entry: the phases of one
// expression may differ in the meshes they name and in the type.
struct ExpressionPhaseMeshDeformation {
    n2io::PersistentId expressionPhaseId;
    n2io::PersistentId meshId;
    DeformationType deformationType;
};

// Per-unit-id view of `ExpressionPhaseMeshDeformationUnit`.
template<class TAccess>
class ExpressionPhaseMeshDeformations {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    ExpressionPhaseMeshDeformations(const ExpressionPhaseMeshDeformations<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<ExpressionPhaseMeshDeformation, TAccess>> deformations() const;

private:
    template<class>
    friend class ExpressionPhaseMeshDeformations;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER ExpressionPhaseMeshDeformations(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL ExpressionPhaseMeshDeformations<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL ExpressionPhaseMeshDeformations<ReadOnly>;

}  // namespace dna3
