// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/Joint.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/MeshDeformer.h"

#include <cstdint>

namespace dnac2 {

class SkinWeightDeformer : public MeshDeformer {
public:
    struct Influence {
        float weight;
        std::uint16_t jointIndex;
    };

public:
    SkinWeightDeformer(ConstArrayView<const Vector<Influence>> skinWeights, ConstArrayView<Joint> joints);

    ConstArrayView<Vector<Influence>> getSkinWeights() const;

    void deform(Mesh& mesh) const override;
    void inverseDeform(Mesh& mesh) const override;

    std::uint32_t getVertexCount() const;

private:
    fmat4 getCombinedSkinningMatrix(std::uint32_t vertexIndex) const;

private:
    ConstArrayView<const Vector<Influence>> skinWeights;
    ConstArrayView<Joint> joints;
};

}  // namespace dnac2
