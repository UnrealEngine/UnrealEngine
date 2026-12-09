// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/CorrectiveBlendShape.h"

#include <numeric>

namespace dnac2 {

CorrectiveBlendShape::CorrectiveBlendShape(ConstArrayView<std::uint32_t> vertexIndices_,
                                           ConstArrayView<fvec3> deltas_,
                                           std::uint32_t meshVertexCount,
                                           const allocator_type& allocator) :
    deltas{allocator},
    vertexIndices{allocator},
    vertexCount{meshVertexCount} {

    assert(deltas_.size() == vertexIndices_.size());
    vertexIndices.assign(vertexIndices_.begin(), vertexIndices_.end());
    deltas.assign(deltas_.begin(), deltas_.end());
}

CorrectiveBlendShape::CorrectiveBlendShape(const allocator_type& allocator) :
    deltas{allocator},
    vertexIndices{allocator},
    vertexCount{} {
}

CorrectiveBlendShape::CorrectiveBlendShape(std::uint32_t meshVertexCount, const allocator_type& allocator) :
    deltas{allocator},
    vertexIndices{allocator},
    vertexCount{meshVertexCount} {
}

CorrectiveBlendShape::CorrectiveBlendShape(const CorrectiveBlendShape& rhs, const allocator_type& allocator) :
    deltas{rhs.deltas, allocator},
    vertexIndices{rhs.vertexIndices, allocator},
    vertexCount{rhs.vertexCount} {
}

CorrectiveBlendShape::CorrectiveBlendShape(CorrectiveBlendShape&& rhs, const allocator_type& allocator) :
    deltas{std::move(rhs.deltas), allocator},
    vertexIndices{std::move(rhs.vertexIndices), allocator},
    vertexCount{rhs.vertexCount} {
}

CorrectiveBlendShape::CorrectiveBlendShape(ConstArrayView<std::uint32_t> vertexIndices_,
                                           ConstArrayView<float> deltaXs,
                                           ConstArrayView<float> deltaYs,
                                           ConstArrayView<float> deltaZs,
                                           std::uint32_t meshVertexCount,
                                           const allocator_type& allocator) :
    deltas{allocator},
    vertexIndices{allocator},
    vertexCount{meshVertexCount} {

    const auto deltaCount = deltaXs.size();

    assert(vertexIndices_.size() == deltaCount);
    assert(deltaYs.size() == deltaCount);
    assert(deltaZs.size() == deltaCount);

    deltas.reserve(deltaCount);
    for (std::size_t deltaIndex = 0; deltaIndex < deltaCount; ++deltaIndex) {
        deltas.emplace_back(deltaXs[deltaIndex], deltaYs[deltaIndex], deltaZs[deltaIndex]);
    }

    vertexIndices.assign(vertexIndices_.begin(), vertexIndices_.end());
}

bool CorrectiveBlendShape::isDense() const {
    return deltas.size() == vertexCount;
}

bool CorrectiveBlendShape::isSparse() const {
    return deltas.size() < vertexCount;
}

void CorrectiveBlendShape::sparsify(float cutOff) {
    const float cutOff2 = cutOff * cutOff;
    std::uint32_t di = 0u;
    for (std::size_t si = 0u; si < vertexIndices.size(); si++) {
        const auto& sourceDelta = deltas[si];
        const float magnitude2 = tdm::dot(sourceDelta, sourceDelta);
        if (magnitude2 > cutOff2) {
            vertexIndices[di] = vertexIndices[si];
            deltas[di] = sourceDelta;
            ++di;
        }
    }
    deltas.resize(di);
    vertexIndices.resize(di);
}

void CorrectiveBlendShape::densify() {
    if (isDense()) {
        return;
    }
    const auto deltasCount = static_cast<std::uint32_t>(deltas.size());
    deltas.resize(vertexCount);
    vertexIndices.resize(vertexCount);
    for (std::uint32_t iPlusOne = deltasCount; iPlusOne > 0; iPlusOne--) {
        std::uint32_t i = iPlusOne - 1u;
        auto sourceDelta = deltas[i];
        deltas[i] = {};
        deltas[vertexIndices[i]] = sourceDelta;
        vertexIndices[i] = i;
    }
    std::iota(std::next(vertexIndices.begin(), static_cast<decltype(deltas)::difference_type>(deltasCount)),
              vertexIndices.end(),
              deltasCount);
}

void CorrectiveBlendShape::addWeighted(const CorrectiveBlendShape& rhs, float weight) {
    if (rhs.deltas.empty()) {
        return;
    }
    assert(getMeshVertexCount() == rhs.getMeshVertexCount());
    densify();
    const auto rhsDeltas = rhs.getDeltas();
    const auto rhsVertexIndices = rhs.getVertexIndices();
    const auto deltaCount = static_cast<std::uint32_t>(rhsDeltas.size());

    for (std::uint32_t i = 0u; i < deltaCount; i++) {
        deltas[rhsVertexIndices[i]] += rhsDeltas[i] * weight;
    }
}

std::uint32_t CorrectiveBlendShape::getMeshVertexCount() const {
    return vertexCount;
}

void CorrectiveBlendShape::setMeshVertexCount(std::uint32_t meshVertexCount) {
    densify();
    deltas.resize(meshVertexCount);
    vertexIndices.resize(meshVertexCount);
    std::iota(std::next(vertexIndices.begin(), static_cast<decltype(vertexIndices)::difference_type>(vertexCount)),
              vertexIndices.end(),
              vertexCount);
    vertexCount = meshVertexCount;
}

ConstArrayView<std::uint32_t> CorrectiveBlendShape::getVertexIndices() const {
    return ConstArrayView<std::uint32_t>{vertexIndices};
}

ArrayView<fvec3> CorrectiveBlendShape::getDeltas() {
    return ArrayView<fvec3>{deltas};
}

ConstArrayView<fvec3> CorrectiveBlendShape::getDeltas() const {
    return ConstArrayView<fvec3>{deltas};
}

void CorrectiveBlendShape::clear() {
    deltas.clear();
    vertexIndices.clear();
}

}  // namespace dnac2
