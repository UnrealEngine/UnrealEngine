// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/SculptToCBSExpressionFunction.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

SculptToCBSExpressionFunction::SculptToCBSExpressionFunction(MemoryResource* memRes_) :
    memRes{memRes_} {
}

void SculptToCBSExpressionFunction::calculate(const ExpressionCalculationData& expressionCalculationData,
                                              ConstArrayView<RawExpression> /*unused*/,
                                              RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::JointsOnly)) {
        return;
    }

    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        assert(expressionCalculationData.getJointCount() == outputExpression.phases[phaseIndex].joints.size());
        Vector<Joint> jointHierarchy = makeJointHierarchy(expressionCalculationData,
                                                          outputExpression,
                                                          static_cast<std::uint16_t>(phaseIndex),
                                                          VersionForCalculation::Latest,
                                                          VersionForCalculation::Latest,
                                                          memRes);
        assert(outputExpression.meshIndices.size() == outputExpression.deformationTypes.size());
        assert(outputExpression.meshIndices.size() == outputExpression.phases[phaseIndex].sculpts.size());
        assert(outputExpression.meshIndices.size() == outputExpression.phases[phaseIndex].correctiveBlendShapes.size());

        for (std::size_t i = 0u; i < outputExpression.meshIndices.size(); i++) {
            const auto deformationType = outputExpression.deformationTypes[i];
            if (deformationType == DeformationType::JointsOnly) {
                continue;
            }

            std::uint16_t meshIndex = outputExpression.meshIndices[i];
            assert(meshIndex < expressionCalculationData.getMeshCount());

            const auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
            assert(meshIndex < neutralMeshes.size());
            const auto& neutralMesh = neutralMeshes[meshIndex];
            Mesh sculpt{outputExpression.phases[phaseIndex].sculpts[i], memRes};

            assert(sculpt.getVertexCount() == neutralMesh.getVertexCount());

            if (deformationType == DeformationType::JointsAndBlendShapes) {
                const auto& neutralSkinWeights = expressionCalculationData.skinWeights.back().data;
                assert(meshIndex < neutralSkinWeights.size());

                ConstArrayView<Vector<SkinWeightDeformer::Influence>> skinWeights{neutralSkinWeights[meshIndex]};
                SkinWeightDeformer skinWeightDeformer{skinWeights, ArrayView<Joint>{jointHierarchy}};
                skinWeightDeformer.inverseDeform(sculpt);
            }

            const std::uint32_t vertexCount = sculpt.getVertexCount();
            auto& outputCBS = outputExpression.phases[phaseIndex].correctiveBlendShapes[i];
            outputCBS.setMeshVertexCount(neutralMesh.getVertexCount());
            outputCBS.densify();
            auto vertexDeltas = outputCBS.getDeltas();

            for (std::uint32_t vtx = 0u; vtx < vertexCount; vtx++) {
                vertexDeltas[vtx] = sculpt[vtx] - neutralMesh[vtx];
            }
            outputCBS.sparsify();
        }
        outputExpression.phases[phaseIndex].lastCleanCorrectiveBlendShapes =
            outputExpression.phases[phaseIndex].correctiveBlendShapes;
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;
    }
}

ConstArrayView<std::uint16_t> SculptToCBSExpressionFunction::getDependencies() const {
    return {};
}

}  // namespace dnac2
