// Copyright Epic Games, Inc. All Rights Reserved.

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

bool isJointInJointGroup(std::uint16_t jointIndex,
                         std::uint16_t jointGroupIndex,
                         const ExpressionCalculationData& expressionCalculationData) {
    const auto& jointGroup = expressionCalculationData.jointGroups[jointGroupIndex];
    return std::find(jointGroup.begin(), jointGroup.end(), jointIndex) != jointGroup.end();
}

bool canJointBeProcessedUsingThisExpression(std::uint16_t jointIndex,
                                            ConstArrayView<std::uint16_t> splitJointIndices_,
                                            const ExpressionCalculationData& expressionCalculationData) {
    bool isInJointGroup = false;

    for (std::size_t i = 0; i < splitJointIndices_.size(); ++i) {
        const auto splitJointIndex = splitJointIndices_[i];
        assert(splitJointIndex < expressionCalculationData.splitJoints.size());

        const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];

        if (isJointInJointGroup(jointIndex, splitJoint.jointGroupIndex, expressionCalculationData)) {
            isInJointGroup = true;
            if (splitJoint.multiplier == 0.0f) {
                return false;
            }
        }
    }
    return isInJointGroup;
}

bool isJointInZeroMultipliedJointGroupForExpression(std::uint16_t jointIndex,
                                                    ConstArrayView<std::uint16_t> splitJointIndices_,
                                                    const ExpressionCalculationData& expressionCalculationData) {
    for (std::size_t i = 0; i < splitJointIndices_.size(); ++i) {
        const auto splitJointIndex = splitJointIndices_[i];

        assert(splitJointIndex < expressionCalculationData.splitJoints.size());
        const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];
        if (splitJoint.multiplier == 0.0f) {
            if (isJointInJointGroup(jointIndex, splitJoint.jointGroupIndex, expressionCalculationData)) {
                return true;
            }
        }
    }
    return false;
}

enum JointState : std::uint8_t {
    NotProcessed,
    Processed,
    MaybeZero
};

enum JointStatePerExpression : std::uint8_t {
    NotProcessing,
    Processing,
    MaybePruned
};

struct JointScore {
    std::uint16_t expressionIndex;
    std::uint16_t score;
};

static std::uint16_t calculateJointScore(const JointTransformationRad& joint) {
    std::array<float, 9> attrValues = {joint.translation[0],
                                       joint.translation[1],
                                       joint.translation[2],
                                       joint.rotation[0].value,
                                       joint.rotation[1].value,
                                       joint.rotation[2].value,
                                       joint.scale[0],
                                       joint.scale[1],
                                       joint.scale[2]};
    return static_cast<std::uint16_t>(
        std::count_if(attrValues.begin(), attrValues.end(), [](float value) { return std::fabs(value) >= 1e-9f; }));
}

void CombineExpressionFunction::calculateJoints(const ExpressionCalculationData& expressionCalculationData,
                                                ConstArrayView<RawExpression> rawExpressions,
                                                RawExpression& outputExpression) const {
    if (isDeformationTypeOnly(outputExpression, DeformationType::BlendShapesOnly)) {
        return;
    }
    const auto jointCount = expressionCalculationData.getJointCount();
    for (std::size_t phaseIndex = {}; phaseIndex < outputExpression.phases.size(); ++phaseIndex) {
        outputExpression.phases[phaseIndex].joints.resize(jointCount);
        Vector<JointState> jointStates{jointCount, JointState::NotProcessed, memRes};
        // For each joint, a pair of <derived expression index, score> to determine which derived expression
        // to use for the MaybeZero case
        Vector<JointScore> jointScores{jointCount, {}, memRes};

        for (std::size_t i = 0; i < derivedExpressionIndices.size(); ++i) {
            const auto& derivedSplitJointIndices = splitJointIndices[i];
            Vector<JointStatePerExpression> jointStatesPerExpression{jointCount, JointStatePerExpression::NotProcessing, memRes};
            const auto& derivedExpression = rawExpressions[derivedExpressionIndices[i]];
            assert(outputExpression.phases.size() == derivedExpression.phases.size());

            for (std::size_t j = derivedSplitJointIndices.size(); j > 0; --j) {
                const auto splitJointIndex = derivedSplitJointIndices[j - 1];

                assert(splitJointIndex < expressionCalculationData.splitJoints.size());
                const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];

                if (splitJoint.multiplier == 0.0f) {
                    continue;
                }

                assert(splitJoint.jointGroupIndex < expressionCalculationData.jointGroups.size());
                for (std::uint16_t jointIndex : expressionCalculationData.jointGroups[splitJoint.jointGroupIndex]) {
                    assert(jointIndex < jointCount);
                    if ((jointStates[jointIndex] == JointState::Processed) ||
                        (jointStatesPerExpression[jointIndex] == JointStatePerExpression::MaybePruned)) {
                        continue;
                    }
                    if (isJointInZeroMultipliedJointGroupForExpression(jointIndex,
                                                                       ConstArrayView<std::uint16_t>{derivedSplitJointIndices},
                                                                       expressionCalculationData)) {
                        // joint cannot be processed using this expression
                        continue;
                    }

                    auto& destJoint = outputExpression.phases[phaseIndex].joints[jointIndex];
                    if (jointStatesPerExpression[jointIndex] == JointStatePerExpression::NotProcessing) {
                        const auto& derivedJoint = derivedExpression.phases[phaseIndex].joints[jointIndex];
                        // For the case where all derived expressions have at least one value for this joint that is maybe pruned,
                        // we make a list of scores, to later use to determine which expression should we use to calculate main
                        // expression with (in the calculation of MaybeZero joints after this loop).
                        // The max joint score is 6 (3 for translation attributes, and 3 for rotation). For each zero in derived
                        // joint values, the score is decremented. Later, we use the derived expression with highest score to
                        // calculate value for joint in main expression.
                        const auto score = calculateJointScore(derivedJoint);
                        // if this derived expression has higher score than previous, set it as the expression to use
                        if (score > jointScores[jointIndex].score) {
                            jointScores[jointIndex].expressionIndex = static_cast<std::uint16_t>(i);
                            jointScores[jointIndex].score = score;
                        }

                        constexpr std::uint16_t jointAttributeCount = 9u;
                        if (score != jointAttributeCount) {
                            // if the value for this joint in derived expression is zero, maybe it was pruned -> try another
                            // expression
                            jointStatesPerExpression[jointIndex] = JointStatePerExpression::MaybePruned;
                            continue;
                        }
                        destJoint = derivedJoint;
                    }

                    destJoint.rotation -= splitJoint.rotation;

                    destJoint /= splitJoint.multiplier;
                    jointStatesPerExpression[jointIndex] = JointStatePerExpression::Processing;
                }
            }

            for (std::size_t j = 0; j < jointStatesPerExpression.size(); ++j) {
                if (jointStatesPerExpression[j] == JointStatePerExpression::Processing) {
                    jointStates[j] = JointState::Processed;
                }
                if (jointStatesPerExpression[j] == JointStatePerExpression::MaybePruned) {
                    jointStates[j] = JointState::MaybeZero;
                }
            }
        }

        // If there are joints that haven't been calculated yet because their values were zero in all derived expressions - then
        // we assume that those values should actually be zero, and that's not the result of pruning in all derived expressions.
        // This is our best guess, because if the values were actually pruned in all derived expressions, we cannot retrieve the
        // value for the main expressions, because the information was lost. So, we assume that that cannot happen, and even if it
        // can, we cannot detect that it did.
        for (std::uint16_t jointIndex = 0; jointIndex < static_cast<std::uint16_t>(jointStates.size()); ++jointIndex) {
            if (jointStates[jointIndex] == JointState::MaybeZero) {
                const std::uint16_t expressionToUse = jointScores[jointIndex].expressionIndex;
                const auto& derivedSplitJointIndices = splitJointIndices[expressionToUse];
                if (!canJointBeProcessedUsingThisExpression(jointIndex,
                                                            ConstArrayView<std::uint16_t>{derivedSplitJointIndices},
                                                            expressionCalculationData)) {
                    continue;
                }
                bool startedProcessing = false;
                for (std::size_t j = derivedSplitJointIndices.size(); j > 0; --j) {
                    const auto splitJointIndex = derivedSplitJointIndices[j - 1];

                    assert(splitJointIndex < expressionCalculationData.splitJoints.size());
                    const auto& splitJoint = expressionCalculationData.splitJoints[splitJointIndex];

                    if (!isJointInJointGroup(jointIndex, splitJoint.jointGroupIndex, expressionCalculationData)) {
                        continue;
                    }
                    auto& destJoint = outputExpression.phases[phaseIndex].joints[jointIndex];

                    if (!startedProcessing) {
                        destJoint =
                            rawExpressions[derivedExpressionIndices[expressionToUse]].phases[phaseIndex].joints[jointIndex];
                    }

                    destJoint.rotation -= splitJoint.rotation;

                    destJoint /= splitJoint.multiplier;
                    startedProcessing = true;
                }
                jointStates[jointIndex] = JointState::Processed;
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
