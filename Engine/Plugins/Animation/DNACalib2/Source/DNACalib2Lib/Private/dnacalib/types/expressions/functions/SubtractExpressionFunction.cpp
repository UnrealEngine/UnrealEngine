// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/SubtractExpressionFunction.h"

#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

SubtractExpressionFunction::SubtractExpressionFunction(std::uint16_t minuendExpressionIndex,
                                                       std::uint16_t subtrahendExpressionIndex,
                                                       float minuendMultiplier,
                                                       float subtrahendMultiplier) :
    expressionIndices{minuendExpressionIndex, subtrahendExpressionIndex},
    expressionMultipliers{minuendMultiplier, subtrahendMultiplier} {
}

void SubtractExpressionFunction::calculate(const ExpressionCalculationData& expressionCalculationData,
                                           ConstArrayView<RawExpression> rawExpressions,
                                           RawExpression& outputExpression) const {
    assert(outputExpression.deformationTypes.size() == outputExpression.meshIndices.size());
    const RawExpression& minuend = rawExpressions[expressionIndices[0]];
    const RawExpression& subtrahend = rawExpressions[expressionIndices[1]];
    const float minuendMultiplier = expressionMultipliers[0];
    const float subtrahendMultiplier = expressionMultipliers[1];

    const auto jointCount = expressionCalculationData.getJointCount();

    assert((minuend.phases.size() == subtrahend.phases.size()) ||
           (std::min(minuend.phases.size(), subtrahend.phases.size()) == 1ul));
    assert((outputExpression.phases.size() == minuend.phases.size()) ||
           (std::min(outputExpression.phases.size(), minuend.phases.size()) == 1ul));

    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].joints.resize(jointCount);
        outputExpression.phases[phaseIndex].correctiveBlendShapes.clear();
        outputExpression.phases[phaseIndex].correctiveBlendShapes.resize(outputExpression.meshIndices.size());

        const std::uint16_t minuendPhaseIndex =
            (minuend.phases.size() == outputExpression.phases.size() ? static_cast<std::uint16_t>(phaseIndex) : std::uint16_t{});
        const std::uint16_t subtrahendPhaseIndex =
            (subtrahend.phases.size() == outputExpression.phases.size() ? static_cast<std::uint16_t>(phaseIndex)
                                                                        : std::uint16_t{});

        assert(minuend.phases[minuendPhaseIndex].joints.size() == jointCount);
        assert(subtrahend.phases[subtrahendPhaseIndex].joints.size() == jointCount);

        for (std::uint16_t jntIdx = 0u; jntIdx < jointCount; jntIdx++) {
            const auto& minuendJoint = minuend.phases[minuendPhaseIndex].joints[jntIdx] * minuendMultiplier;
            const auto& subtrahendJoint = subtrahend.phases[subtrahendPhaseIndex].joints[jntIdx] * subtrahendMultiplier;
            outputExpression.phases[phaseIndex].joints[jntIdx] = minuendJoint - subtrahendJoint;
        }

        for (std::size_t i = 0u; i < outputExpression.meshIndices.size(); i++) {
            if (outputExpression.deformationTypes[i] != DeformationType::JointsOnly) {
                const std::uint16_t meshIndex = outputExpression.meshIndices[i];
                assert(meshIndex < expressionCalculationData.getMeshCount());
                auto& outputBlendShape = outputExpression.phases[phaseIndex].correctiveBlendShapes[i];
                outputBlendShape.setMeshVertexCount(
                    expressionCalculationData.neutralMeshes.back().data[meshIndex].getVertexCount());

                const auto& minuendBlendShape =
                    minuend.phases[minuendPhaseIndex].correctiveBlendShapes[findMeshPosition(minuend, meshIndex)];
                outputBlendShape.addWeighted(minuendBlendShape, minuendMultiplier);

                const auto& subtrahendBlendShape =
                    subtrahend.phases[subtrahendPhaseIndex].correctiveBlendShapes[findMeshPosition(subtrahend, meshIndex)];
                outputBlendShape.addWeighted(subtrahendBlendShape, subtrahendMultiplier * (-1.0f));

                outputBlendShape.sparsify();
            }
        }
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;
        outputExpression.phases[phaseIndex].lastCleanCorrectiveBlendShapes =
            outputExpression.phases[phaseIndex].correctiveBlendShapes;
    }
}

ConstArrayView<std::uint16_t> SubtractExpressionFunction::getDependencies() const {
    return ConstArrayView<std::uint16_t>{expressionIndices};
}

}  // namespace dnac2
