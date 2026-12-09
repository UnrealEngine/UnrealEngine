// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/DivideExpressionFunction.h"

#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

DivideExpressionFunction::DivideExpressionFunction(std::uint16_t sourceExpressionIndex_,
                                                   ConstArrayView<std::uint16_t> splitMapIndices_,
                                                   ConstArrayView<std::uint16_t> splitJointIndices_,
                                                   MemoryResource* memRes) :
    sourceExpressionIndex{sourceExpressionIndex_},
    splitMapIndices{splitMapIndices_.begin(), splitMapIndices_.end(), memRes},
    splitJointIndices{splitJointIndices_.begin(), splitJointIndices_.end(), memRes} {
}

void DivideExpressionFunction::calculate(const ExpressionCalculationData& expressionCalculationData,
                                         ConstArrayView<RawExpression> rawExpressions,
                                         RawExpression& outputExpression) const {
    const RawExpression& sourceExpression = rawExpressions[sourceExpressionIndex];
    calculateJoints(expressionCalculationData, sourceExpression, outputExpression);
    calculateCBS(expressionCalculationData, sourceExpression, outputExpression);
    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;
        outputExpression.phases[phaseIndex].lastCleanCorrectiveBlendShapes =
            outputExpression.phases[phaseIndex].correctiveBlendShapes;
    }
}

void DivideExpressionFunction::calculateJoints(const ExpressionCalculationData& expressionCalculationData,
                                               const RawExpression& sourceExpression,
                                               RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::BlendShapesOnly)) {
        return;
    }
    assert(outputExpression.phases.size() == sourceExpression.phases.size());
    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].joints.clear();
        outputExpression.phases[phaseIndex].joints.resize(expressionCalculationData.getJointCount());
        Vector<bool> processingJoints(outputExpression.phases[phaseIndex].joints.size(),
                                      false,
                                      splitJointIndices.get_allocator().getMemoryResource());
        for (std::uint16_t splitJointIndex : splitJointIndices) {
            assert(splitJointIndex < expressionCalculationData.splitJoints.size());
            const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];
            assert(splitJoint.jointGroupIndex < expressionCalculationData.jointGroups.size());
            for (std::uint16_t jointIndex : expressionCalculationData.jointGroups[splitJoint.jointGroupIndex]) {
                assert(jointIndex < sourceExpression.phases[phaseIndex].joints.size());
                assert(jointIndex < outputExpression.phases[phaseIndex].joints.size());
                const auto& sourceJoint = sourceExpression.phases[phaseIndex].joints[jointIndex];
                auto& destJoint = outputExpression.phases[phaseIndex].joints[jointIndex];
                if (!processingJoints[jointIndex]) {
                    // if this is the first split joint for this joint, use the source joint, otherwise, use the previously
                    // calculated derived expression joint
                    destJoint = sourceJoint * splitJoint.multiplier;
                } else {
                    destJoint = destJoint * splitJoint.multiplier;
                }

                destJoint.rotation += splitJoint.rotation;
                processingJoints[jointIndex] = true;
            }
        }
    }
}

void DivideExpressionFunction::calculateCBS(const ExpressionCalculationData& expressionCalculationData,
                                            const RawExpression& sourceExpression,
                                            RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::JointsOnly)) {
        return;
    }

    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].correctiveBlendShapes.clear();
        outputExpression.phases[phaseIndex].correctiveBlendShapes.resize(outputExpression.meshIndices.size());
        auto* memRes = splitMapIndices.get_allocator().getMemoryResource();
        const auto mergedSplitMaps =
            mergeSplitMaps(expressionCalculationData, ConstArrayView<std::uint16_t>{splitMapIndices}, memRes);

        for (const auto& splitMap : mergedSplitMaps) {
            const std::uint16_t meshIndex = splitMap.meshIndex;
            const std::uint16_t destMeshPos = findMeshPosition(outputExpression, meshIndex);
            const std::uint16_t sourceMeshPos = findMeshPosition(sourceExpression, meshIndex);

            if (outputExpression.deformationTypes[destMeshPos] == DeformationType::JointsOnly) {
                continue;
            }

            auto& outputBlendShape = outputExpression.phases[phaseIndex].correctiveBlendShapes[destMeshPos];
            outputBlendShape = sourceExpression.phases[phaseIndex].correctiveBlendShapes[sourceMeshPos];

            auto outputDeltas = outputBlendShape.getDeltas();
            const auto outputVertexIndices = outputBlendShape.getVertexIndices();
            const auto deltaCount = static_cast<std::uint32_t>(outputDeltas.size());

            for (std::uint32_t i = 0u; i < deltaCount; i++) {
                const std::uint32_t vertexIndex = outputVertexIndices[i];
                outputDeltas[i] *= splitMap.weights[vertexIndex];
            }
            outputBlendShape.sparsify();
        }
    }
}

ConstArrayView<std::uint16_t> DivideExpressionFunction::getDependencies() const {
    return ConstArrayView<std::uint16_t>{&sourceExpressionIndex, 1u};
}

}  // namespace dnac2
