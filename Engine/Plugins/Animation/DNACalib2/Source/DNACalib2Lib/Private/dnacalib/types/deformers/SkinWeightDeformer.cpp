// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/deformers/SkinWeightDeformer.h"

#include <cassert>

namespace dnac2 {

SkinWeightDeformer::SkinWeightDeformer(ConstArrayView<const Vector<Influence>> skinWeights_, ConstArrayView<Joint> joints_) :
    skinWeights{skinWeights_},
    joints{joints_} {
}

ConstArrayView<Vector<SkinWeightDeformer::Influence>> SkinWeightDeformer::getSkinWeights() const {
    return ConstArrayView<Vector<SkinWeightDeformer::Influence>>{skinWeights};
}

void SkinWeightDeformer::deform(Mesh& mesh) const {
    assert(mesh.getVertexCount() == getVertexCount());

    for (std::uint32_t vtx = 0u; vtx < static_cast<std::uint32_t>(skinWeights.size()); vtx++) {
        const fvec4 vtxBind{mesh[vtx][0], mesh[vtx][1], mesh[vtx][2], 1.0f};
        const fvec4 deformedVtx = vtxBind * getCombinedSkinningMatrix(vtx);
        mesh[vtx][0] = deformedVtx[0];
        mesh[vtx][1] = deformedVtx[1];
        mesh[vtx][2] = deformedVtx[2];
    }
}

void SkinWeightDeformer::inverseDeform(Mesh& mesh) const {
    assert(mesh.getVertexCount() == getVertexCount());

    for (std::uint32_t vtx = 0u; vtx < static_cast<std::uint32_t>(skinWeights.size()); vtx++) {
        const fvec4 deformedVtx{mesh[vtx][0], mesh[vtx][1], mesh[vtx][2], 1.0f};

        const fvec4 vtxBind = deformedVtx * tdm::inverse(getCombinedSkinningMatrix(vtx));
        mesh[vtx][0] = vtxBind[0];
        mesh[vtx][1] = vtxBind[1];
        mesh[vtx][2] = vtxBind[2];
    }
}

std::uint32_t SkinWeightDeformer::getVertexCount() const {
    return static_cast<std::uint32_t>(skinWeights.size());
}

fmat4 SkinWeightDeformer::getCombinedSkinningMatrix(std::uint32_t vertexIndex) const {
    fmat4 combinedSkinningMatrix{};
    if (skinWeights[vertexIndex].size() == 0) {
        return tdm::fmat4::identity();
    }
    for (const auto& jointWeight : skinWeights[vertexIndex]) {
        const std::uint16_t jntIdx = jointWeight.jointIndex;
        combinedSkinningMatrix += jointWeight.weight * joints[jntIdx].getSkinningMatrix();
    }
    return combinedSkinningMatrix;
}

}  // namespace dnac2
