// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/rig/RigDelta.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/utils/FormatString.h"

#include <cassert>
#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

class RigDelta::Impl {
public:
    Impl(ConstArrayView<std::uint16_t> expressionIndices, const RigDefinitionReader* rdfReader, MemoryResource* memRes) :
        indices{expressionIndices.begin(), expressionIndices.end(), memRes},
        jointsDeltas{memRes},
        vertexIndicesDeltas{memRes},
        deltasDeltas{memRes} {
        const auto expressionCount = indices.size();
        jointsDeltas.resize(expressionCount);
        vertexIndicesDeltas.resize(expressionCount);
        deltasDeltas.resize(expressionCount);
        for (std::size_t i = {}; i < expressionCount; ++i) {
            const auto expressionIndex = indices[i];
            const auto phaseCount = rdfReader->getExpressionPhaseCount(expressionIndex);
            jointsDeltas[i].resize(phaseCount);
            vertexIndicesDeltas[i].resize(phaseCount);
            deltasDeltas[i].resize(phaseCount);
            for (std::uint16_t phaseIndex = {}; phaseIndex < phaseCount; ++phaseIndex) {
                const auto meshCount = rdfReader->getExpressionMeshIndices(expressionIndex).size();
                vertexIndicesDeltas[i][phaseIndex].resize(meshCount);
                deltasDeltas[i][phaseIndex].resize(meshCount);
            }
        }
    }

    ConstArrayView<std::uint16_t> getExpressionIndices() const {
        return ConstArrayView<std::uint16_t>{indices};
    }

    ConstArrayView<float> getJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex) const {
        status.reset();
        const auto index = findExpressionIndex(expressionIndex);
        if ((index < jointsDeltas.size()) && (phaseIndex < jointsDeltas[index].size())) {
            return ConstArrayView<float>{jointsDeltas[index][phaseIndex]};
        }
        return {};
    }

    ConstArrayView<std::uint32_t> getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                       std::uint16_t phaseIndex,
                                                                       std::uint16_t meshIndex) const {
        status.reset();
        const auto index = findExpressionIndex(expressionIndex);
        if ((index < vertexIndicesDeltas.size()) && (phaseIndex < vertexIndicesDeltas[index].size()) &&
            (meshIndex < vertexIndicesDeltas[index][phaseIndex].size())) {
            return ConstArrayView<std::uint32_t>{vertexIndicesDeltas[index][phaseIndex][meshIndex]};
        }
        return {};
    }

    ConstArrayView<fvec3> getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                        std::uint16_t phaseIndex,
                                                        std::uint16_t meshIndex) const {
        status.reset();
        const auto index = findExpressionIndex(expressionIndex);
        if ((index < deltasDeltas.size()) && (phaseIndex < deltasDeltas[index].size()) &&
            (meshIndex < deltasDeltas[index][phaseIndex].size())) {
            return ConstArrayView<fvec3>{deltasDeltas[index][phaseIndex][meshIndex]};
        }
        return {};
    }

    void setJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex, ConstArrayView<float> deltas) {
        status.reset();
        const auto index = findExpressionIndex(expressionIndex);
        if ((index < deltasDeltas.size()) && (phaseIndex < deltasDeltas[index].size())) {
            jointsDeltas[index][phaseIndex].clear();
            jointsDeltas[index][phaseIndex].assign(deltas.begin(), deltas.end());
        }
    }

    void setCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                       std::uint16_t phaseIndex,
                                       std::uint16_t meshIndex,
                                       ConstArrayView<std::uint32_t> vertexIndices,
                                       ConstArrayView<fvec3> deltas) {
        status.reset();
        const auto index = findExpressionIndex(expressionIndex);
        if ((vertexIndices.size() == deltas.size()) && (index < vertexIndicesDeltas.size()) && (index < deltasDeltas.size()) &&
            (phaseIndex < vertexIndicesDeltas[index].size()) && (phaseIndex < deltasDeltas[index].size()) &&
            (meshIndex < vertexIndicesDeltas[index][phaseIndex].size()) && (meshIndex < deltasDeltas[index][phaseIndex].size())) {

            vertexIndicesDeltas[index][phaseIndex][meshIndex].clear();
            vertexIndicesDeltas[index][phaseIndex][meshIndex].assign(vertexIndices.begin(), vertexIndices.end());
            deltasDeltas[index][phaseIndex][meshIndex].clear();
            deltasDeltas[index][phaseIndex][meshIndex].assign(deltas.begin(), deltas.end());
        }
    }

private:
    std::uint16_t findExpressionIndex(std::uint16_t expressionIndex) const {
        for (std::size_t i = 0; i < indices.size(); ++i) {
            if (expressionIndex == indices[i]) {
                return static_cast<std::uint16_t>(i);
            }
        }
        const auto message = formatString(indices.get_allocator().getMemoryResource(),
                                          "Expression index (%hu) not found in RigDelta.",
                                          expressionIndex);
        status.set(NoDeltaForExpressionError, message.c_str());
        return {};
    }

private:
    static sc::StatusProvider status;

    Vector<std::uint16_t> indices;
    Vector<Matrix<float>> jointsDeltas;
    Matrix<Matrix<std::uint32_t>> vertexIndicesDeltas;
    Matrix<Matrix<fvec3>> deltasDeltas;
};

const sc::StatusCode RigDelta::NoDeltaForExpressionError{3005, "%s"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider RigDelta::Impl::status{NoDeltaForExpressionError};
#pragma clang diagnostic pop

RigDelta::RigDelta(ConstArrayView<std::uint16_t> expressionIndices,
                   const RigDefinitionReader* rdfReader,
                   MemoryResource* memRes) :
    pImpl{makeScoped<RigDelta::Impl>(expressionIndices, rdfReader, memRes)} {
}

RigDelta::~RigDelta() = default;

ConstArrayView<std::uint16_t> RigDelta::getExpressionIndices() const {
    return pImpl->getExpressionIndices();
}

ConstArrayView<float> RigDelta::getJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex) const {
    return pImpl->getJointDeltas(expressionIndex, phaseIndex);
}

ConstArrayView<std::uint32_t> RigDelta::getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                             std::uint16_t phaseIndex,
                                                                             std::uint16_t meshIndex) const {
    return pImpl->getCorrectiveBlendShapeVertexIndices(expressionIndex, phaseIndex, meshIndex);
}

ConstArrayView<fvec3> RigDelta::getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                              std::uint16_t phaseIndex,
                                                              std::uint16_t meshIndex) const {
    return pImpl->getCorrectiveBlendShapeDeltas(expressionIndex, phaseIndex, meshIndex);
}

void RigDelta::setJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex, ConstArrayView<float> deltas) {
    return pImpl->setJointDeltas(expressionIndex, phaseIndex, deltas);
}

void RigDelta::setCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                             std::uint16_t phaseIndex,
                                             std::uint16_t meshIndex,
                                             ConstArrayView<std::uint32_t> vertexIndices,
                                             ConstArrayView<fvec3> deltas) {
    return pImpl->setCorrectiveBlendShapeDeltas(expressionIndex, phaseIndex, meshIndex, vertexIndices, deltas);
}

}  // namespace dnac2
