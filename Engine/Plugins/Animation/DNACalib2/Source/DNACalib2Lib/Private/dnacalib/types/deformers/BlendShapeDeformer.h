// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/MeshDeformer.h"
#include "dnacalib/types/expressions/RawCalculationData.h"

namespace dnac2 {

class BlendShapeDeformer : public MeshDeformer {
public:
    explicit BlendShapeDeformer(ConstArrayView<std::uint32_t> vertexIndices, ConstArrayView<fvec3> deltas, float multiplier);

    void setBlendShapeMultiplier(float multiplier);
    float getBlendShapeMultiplier() const;

    void deform(Mesh& mesh) const override;
    void inverseDeform(Mesh& mesh) const override;

private:
    ConstArrayView<std::uint32_t> vertexIndices;
    ConstArrayView<fvec3> deltas;
    float multiplier;
};

}  // namespace dnac2
