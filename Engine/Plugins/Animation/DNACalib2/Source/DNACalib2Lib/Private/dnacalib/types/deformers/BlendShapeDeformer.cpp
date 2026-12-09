// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/deformers/BlendShapeDeformer.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dnac2 {

BlendShapeDeformer::BlendShapeDeformer(ConstArrayView<std::uint32_t> vertexIndices_,
                                       ConstArrayView<fvec3> deltas_,
                                       float multiplier_) :
    vertexIndices{vertexIndices_},
    deltas{deltas_},
    multiplier{multiplier_} {
    assert(vertexIndices.size() == deltas.size());
}

void BlendShapeDeformer::setBlendShapeMultiplier(float multiplier_) {
    multiplier = multiplier_;
}

float BlendShapeDeformer::getBlendShapeMultiplier() const {
    return multiplier;
}

void BlendShapeDeformer::deform(Mesh& mesh) const {
    if (multiplier == 0.0f) {
        return;
    }
    auto deltaCount = static_cast<std::uint32_t>(deltas.size());
    for (std::uint32_t i = 0; i < deltaCount; i++) {
        mesh[vertexIndices[i]] += deltas[i] * multiplier;
    }
}

void BlendShapeDeformer::inverseDeform(Mesh& mesh) const {
    if (multiplier == 0.0f) {
        return;
    }
    auto deltaCount = static_cast<std::uint32_t>(deltas.size());
    for (std::uint32_t i = 0; i < deltaCount; i++) {
        mesh[vertexIndices[i]] -= deltas[i] * multiplier;
    }
}

MeshDeformer::~MeshDeformer() = default;

}  // namespace dnac2
