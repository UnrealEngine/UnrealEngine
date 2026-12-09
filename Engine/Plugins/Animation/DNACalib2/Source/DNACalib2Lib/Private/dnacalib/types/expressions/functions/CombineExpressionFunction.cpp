// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/CombineExpressionFunction.h"

#include "dnacalib/types/deformers/BlendShapeDeformer.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/utils/Algorithm.h"

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

CombineExpressionFunction::CombineExpressionFunction(MemoryResource* memRes_) :
    derivedExpressionIndices{memRes_},
    splitMapIndices{memRes_},
    splitJointIndices{memRes_},
    memRes{memRes_} {
}

void CombineExpressionFunction::setDerivedExpression(std::uint16_t derivedExpressionIndex,
                                                     ConstArrayView<std::uint16_t> splitMapIndices_,
                                                     ConstArrayView<std::uint16_t> splitJointIndices_) {
    for (std::size_t i = 0; i < derivedExpressionIndices.size(); ++i) {
        if (derivedExpressionIndices[i] == derivedExpressionIndex) {
            splitMapIndices[i].assign(splitMapIndices_.begin(), splitMapIndices_.end());
            splitJointIndices[i].assign(splitJointIndices_.begin(), splitJointIndices_.end());
            return;
        }
    }
    derivedExpressionIndices.push_back(derivedExpressionIndex);
    splitMapIndices.push_back({splitMapIndices_.begin(), splitMapIndices_.end(), memRes});
    splitJointIndices.push_back({splitJointIndices_.begin(), splitJointIndices_.end(), memRes});
}

// Mirrors calculateCBS: each derived expression contributes its joint with the split rotations unwound, weighted by its stacked
// multiplier M, and the main joint is sum(contributions) / sum(M). When the multipliers add up to 1, this is the sum of the
// derived values minus the split rotations, as RigLogic evaluates it. Above 1, a derived value pruned to zero still adds its M
// and pulls the result toward zero. Unlike calculateCBS, joints are computed in place: those held by no derived expression keep
// their value.
void CombineExpressionFunction::calculateJoints(const ExpressionCalculationData& expressionCalculationData,
                                                ConstArrayView<RawExpression> rawExpressions,
                                                RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::BlendShapesOnly)) {
        return;
    }
    enum JointState : std::uint8_t {
        NotProcessed,
        Processing,
        Excluded
    };
    const auto jointCount = expressionCalculationData.getJointCount();
    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        auto& outputJoints = outputExpression.phases[phaseIndex].joints;
        outputJoints.resize(jointCount);
        Vector<JointTransformationRad> contributionSums{jointCount, JointTransformationRad{}, memRes};
        Vector<float> multiplierSums{jointCount, 0.0f, memRes};

        for (std::size_t i = 0; i < derivedExpressionIndices.size(); ++i) {
            const auto& derivedExpression = rawExpressions[derivedExpressionIndices[i]];
            assert(outputExpression.phases.size() == derivedExpression.phases.size());
            const auto& derivedJoints = derivedExpression.phases[phaseIndex].joints;
            // A blend-shapes-only derived expression has no joints (ExpressionBuilder, Divide) and contributes none, even if
            // its split joints name a group, which the RDF validator allows
            if (derivedJoints.size() < jointCount) {
                continue;
            }
            const auto& derivedSplitJointIndices = splitJointIndices[i];

            Vector<JointState> jointStates{jointCount, JointState::NotProcessed, memRes};
            Vector<JointTransformationRad> contributions{jointCount, JointTransformationRad{}, memRes};
            Vector<float> multipliers{jointCount, 1.0f, memRes};
            // Divide applied d = d * m + r in order; unwinding in reverse without dividing by m (which overflows for tiny m)
            // leaves d - sum(r * multipliers applied after r), i.e. M times the main joint
            for (std::size_t j = derivedSplitJointIndices.size(); j > 0; --j) {
                const auto splitJointIndex = derivedSplitJointIndices[j - 1];
                assert(splitJointIndex < expressionCalculationData.splitJoints.size());
                const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];
                assert(splitJoint.jointGroupIndex < expressionCalculationData.jointGroups.size());
                for (std::uint16_t jointIndex : expressionCalculationData.jointGroups[splitJoint.jointGroupIndex]) {
                    assert(jointIndex < jointCount);
                    if (jointStates[jointIndex] == JointState::Excluded) {
                        continue;
                    }
                    // Also catches the slightly negative and NaN multipliers the RDF validator lets through
                    if (!(splitJoint.multiplier > 0.0f)) {
                        jointStates[jointIndex] = JointState::Excluded;
                        continue;
                    }
                    if (jointStates[jointIndex] == JointState::NotProcessed) {
                        contributions[jointIndex] = derivedJoints[jointIndex];
                        jointStates[jointIndex] = JointState::Processing;
                    }
                    contributions[jointIndex].rotation -= splitJoint.rotation * multipliers[jointIndex];
                    multipliers[jointIndex] *= splitJoint.multiplier;
                }
            }

            for (std::uint16_t jointIndex = 0; jointIndex < jointCount; ++jointIndex) {
                if (jointStates[jointIndex] == JointState::Processing) {
                    contributionSums[jointIndex] += contributions[jointIndex];
                    multiplierSums[jointIndex] += multipliers[jointIndex];
                }
            }
        }

        for (std::uint16_t jointIndex = 0; jointIndex < jointCount; ++jointIndex) {
            if (multiplierSums[jointIndex] > 0.0f) {
                outputJoints[jointIndex] = contributionSums[jointIndex] / multiplierSums[jointIndex];
            }
        }
    }
}

void addSplitMaps(Vector<SplitMap>& sum, ConstArrayView<SplitMap> addends) {
    for (const auto& addend : addends) {
        const std::uint16_t meshIndex = addend.meshIndex;
        auto destSplitMapIt = std::find_if(sum.begin(), sum.end(), [meshIndex](const SplitMap& splitMap) {
            return splitMap.meshIndex == meshIndex;
        });
        if (destSplitMapIt == sum.end()) {
            sum.push_back(addend);
            continue;
        }
        auto& destSplitMap = *destSplitMapIt;
        for (std::size_t i = 0; i < destSplitMap.weights.size(); i++) {
            destSplitMap.weights[i] += addend.weights[i];
        }
    }
}

void addBlendShapes(RawExpression& output, const RawExpression& addend, std::uint16_t phaseIndex) {
    for (std::size_t i = 0u; i < addend.meshIndices.size(); i++) {
        const std::uint16_t meshIndex = addend.meshIndices[i];
        const std::uint16_t outputMeshPosition = findMeshPosition(output, meshIndex);
        assert(outputMeshPosition < output.deformationTypes.size());
        if (output.deformationTypes[outputMeshPosition] != DeformationType::JointsOnly) {
            const auto& addendBlendShape = addend.phases[phaseIndex].correctiveBlendShapes[i];
            output.phases[phaseIndex].correctiveBlendShapes[outputMeshPosition].addWeighted(addendBlendShape, 1.0f);
        }
    }
}

void CombineExpressionFunction::calculateCBS(const ExpressionCalculationData& expressionCalculationData,
                                             ConstArrayView<RawExpression> rawExpressions,
                                             RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::JointsOnly)) {
        return;
    }

    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].correctiveBlendShapes.clear();
        outputExpression.phases[phaseIndex].correctiveBlendShapes.resize(outputExpression.meshIndices.size());
        for (std::size_t i = 0u; i < outputExpression.meshIndices.size(); i++) {
            const std::uint16_t meshIndex = outputExpression.meshIndices[i];
            if (outputExpression.deformationTypes[i] != DeformationType::JointsOnly) {
                const std::uint32_t meshVertexCount =
                    expressionCalculationData.neutralMeshes.back().data[meshIndex].getVertexCount();
                outputExpression.phases[phaseIndex].correctiveBlendShapes[i].setMeshVertexCount(meshVertexCount);
            }
        }

        Vector<SplitMap> splitMapSum{memRes};
        // Lets simplify algorithm below, firstly we dont wont multiple splitMaps per mesh per expression so we will merge them.
        // Now for the sake of simplicity lets focus on single vertex delta. Each derived expression has that vertexDelta defined
        // as originalVertexDelta multiplied by its weight from mergedSplitMap. So if we were to sum vertexDelta from all derived
        // expressions we will get originalVertexDelta multiplied by sum of weights from mergedSplitMaps of all derived
        // expressions.
        // Why is this important? Well we can do the inverse process. Sum all blendshapes form each derived expression and divide
        // by sum of SplitMaps
        for (std::size_t i = 0u; i < derivedExpressionIndices.size(); i++) {
            const auto& derivedExpression = rawExpressions[derivedExpressionIndices[i]];
            assert(outputExpression.phases.size() == derivedExpression.phases.size());
            addBlendShapes(outputExpression, derivedExpression, static_cast<std::uint16_t>(phaseIndex));

            auto mergedDerivedSplitMaps =
                mergeSplitMaps(expressionCalculationData, ConstArrayView<std::uint16_t>{splitMapIndices[i]}, memRes);
            addSplitMaps(splitMapSum, ConstArrayView<SplitMap>{mergedDerivedSplitMaps});
        }

        for (std::size_t mi = 0u; mi < outputExpression.meshIndices.size(); mi++) {
            if (outputExpression.deformationTypes[mi] == DeformationType::JointsOnly) {
                continue;
            }

            auto& blendShape = outputExpression.phases[phaseIndex].correctiveBlendShapes[mi];
            blendShape.sparsify();
            const std::uint16_t meshIndex = outputExpression.meshIndices[mi];
            auto splitMapIt = std::find_if(splitMapSum.begin(), splitMapSum.end(), [meshIndex](const SplitMap& splitMap) {
                return splitMap.meshIndex == meshIndex;
            });
            if (splitMapIt == splitMapSum.end()) {
                continue;
            }
            auto deltas = blendShape.getDeltas();
            auto vertexIndices = blendShape.getVertexIndices();
            for (std::size_t vi = 0u; vi < vertexIndices.size(); vi++) {
                const auto vertexIndex = vertexIndices[vi];
                const auto weight = splitMapIt->weights[vertexIndex];
                if (weight == 0u) {
                    // there is no hope for this delta its lost for eternity
                    continue;
                }
                deltas[vi] /= weight;
            }
        }
    }
}

void CombineExpressionFunction::calculate(const ExpressionCalculationData& expressionCalculationData,
                                          ConstArrayView<RawExpression> rawExpressions,
                                          RawExpression& outputExpression) const {
    calculateJoints(expressionCalculationData, rawExpressions, outputExpression);
    calculateCBS(expressionCalculationData, rawExpressions, outputExpression);
    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;
        outputExpression.phases[phaseIndex].lastCleanCorrectiveBlendShapes =
            outputExpression.phases[phaseIndex].correctiveBlendShapes;
    }
}

ConstArrayView<std::uint16_t> CombineExpressionFunction::getDependencies() const {
    return ConstArrayView<std::uint16_t>{derivedExpressionIndices};
}

}  // namespace dnac2
