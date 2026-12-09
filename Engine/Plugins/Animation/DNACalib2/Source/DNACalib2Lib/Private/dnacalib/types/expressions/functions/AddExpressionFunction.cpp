// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/AddExpressionFunction.h"

#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

AddExpressionFunction::AddExpressionFunction(ConstArrayView<std::uint16_t> expressionIndices_,
                                             ConstArrayView<float> expressionMultipliers_,
                                             MemoryResource* memRes) :
    expressionIndices{memRes},
    expressionMultipliers{memRes} {
    assert(expressionIndices.size() == expressionMultipliers.size());
    expressionIndices.assign(expressionIndices_.begin(), expressionIndices_.end());
    expressionMultipliers.assign(expressionMultipliers_.begin(), expressionMultipliers_.end());
}

void AddExpressionFunction::calculate(const ExpressionCalculationData& expressionCalculationData,
                                      ConstArrayView<RawExpression> rawExpressions,
                                      RawExpression& outputExpression) const {
    assert(outputExpression.deformationTypes.size() == outputExpression.meshIndices.size());

    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].joints.clear();
        const auto jointCount = expressionCalculationData.getJointCount();
        outputExpression.phases[phaseIndex].joints.resize(jointCount);
        for (std::size_t i = 0u; i < expressionIndices.size(); i++) {
            const std::uint16_t expressionIndex = expressionIndices[i];
            const float multiplier = expressionMultipliers[i];
            assert(expressionIndex < rawExpressions.size());
            const auto& addendExpression = rawExpressions[expressionIndex];
            assert((outputExpression.phases.size() == addendExpression.phases.size()) ||
                   (std::min(outputExpression.phases.size(), addendExpression.phases.size()) == 1ul));
            const std::uint16_t addendPhaseIndex =
                (addendExpression.phases.size() == outputExpression.phases.size() ? static_cast<std::uint16_t>(phaseIndex)
                                                                                  : std::uint16_t{});
            for (std::size_t jntIdx = 0u; jntIdx < jointCount; jntIdx++) {
                outputExpression.phases[phaseIndex].joints[jntIdx] +=
                    addendExpression.phases[addendPhaseIndex].joints[jntIdx] * multiplier;
            }
        }

        outputExpression.phases[phaseIndex].correctiveBlendShapes.resize(outputExpression.meshIndices.size());
        for (std::size_t i = 0u; i < outputExpression.meshIndices.size(); i++) {
            if (outputExpression.deformationTypes[i] != DeformationType::JointsOnly) {
                const std::uint16_t meshIndex = outputExpression.meshIndices[i];
                assert(meshIndex < expressionCalculationData.getMeshCount());
                auto& outputBlendShape = outputExpression.phases[phaseIndex].correctiveBlendShapes[i];
                outputBlendShape.setMeshVertexCount(
                    expressionCalculationData.neutralMeshes.back().data[meshIndex].getVertexCount());
                outputBlendShape.clear();

                for (std::size_t j = 0u; j < expressionIndices.size(); j++) {
                    const std::uint16_t expressionIndex = expressionIndices[j];
                    const float multiplier = expressionMultipliers[j];
                    const auto& addendExpression = rawExpressions[expressionIndex];
                    const auto meshPos = findMeshPosition(addendExpression, meshIndex);
                    if (addendExpression.deformationTypes[meshPos] == DeformationType::JointsOnly) {
                        continue;
                    }
                    assert((outputExpression.phases.size() == addendExpression.phases.size()) ||
                           (std::min(outputExpression.phases.size(), addendExpression.phases.size()) == 1ul));
                    const std::uint16_t addendPhaseIndex =
                        (addendExpression.phases.size() == outputExpression.phases.size() ? static_cast<std::uint16_t>(phaseIndex)
                                                                                          : std::uint16_t{});
                    const auto& addendBlendShape = addendExpression.phases[addendPhaseIndex].correctiveBlendShapes[meshPos];
                    if (addendBlendShape.getMeshVertexCount() == outputBlendShape.getMeshVertexCount()) {
                        outputBlendShape.addWeighted(addendBlendShape, multiplier);
                    }
                }
                outputBlendShape.sparsify();
            }
        }
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;
        outputExpression.phases[phaseIndex].lastCleanCorrectiveBlendShapes =
            outputExpression.phases[phaseIndex].correctiveBlendShapes;
    }
}

ConstArrayView<std::uint16_t> AddExpressionFunction::getDependencies() const {
    return ConstArrayView<std::uint16_t>{expressionIndices};
}

}  // namespace dnac2
