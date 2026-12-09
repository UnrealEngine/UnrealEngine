// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/deformers/BlendShapeDeformer.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/utils/Algorithm.h"

#include <cstddef>
#include <cstdint>

namespace dnac2 {

// TODO: put this somewhere else where it makes more sense

inline String<char> getBlendShapeName(StringView meshName, StringView expressionName, MemoryResource* memRes) {
    String<char> blendShapeName{memRes};
    blendShapeName += meshName;
    blendShapeName += "__";
    blendShapeName += expressionName;
    return blendShapeName;
}

inline std::uint16_t findBlendShapeChannelIndexByName(StringView blendShapeName, const Reader* dna) {
    for (std::uint16_t bscIndex = {}; bscIndex < dna->getBlendShapeChannelCount(); ++bscIndex) {
        const auto name = dna->getBlendShapeChannelName(bscIndex);
        if (name == blendShapeName) {
            return bscIndex;
        }
    }
    return std::numeric_limits<std::uint16_t>::max();
}

inline std::uint16_t findBlendShapeTargetIndexByChannelIndex(std::uint16_t meshIndex,
                                                             std::uint16_t blendShapeChannelIndex,
                                                             const Reader* dna) {
    for (std::uint16_t bstIndex = {}; bstIndex < dna->getBlendShapeTargetCount(meshIndex); ++bstIndex) {
        const auto bscIndex = dna->getBlendShapeChannelIndex(meshIndex, bstIndex);
        if (bscIndex == blendShapeChannelIndex) {
            return bstIndex;
        }
    }
    return std::numeric_limits<std::uint16_t>::max();
}

enum class VersionForCalculation {
    LastClean,
    Latest
};

inline Vector<Joint> makeJointHierarchy(const ExpressionCalculationData& expressionCalculationData,
                                        const RawExpression& expression,
                                        std::uint16_t phaseIndex,
                                        VersionForCalculation neutralVersion,
                                        VersionForCalculation deltasVersion,
                                        MemoryResource* memRes) {
    assert(expressionCalculationData.neutralJoints.size() > 0);
    const RawExpression::Phase& phase = expression.phases[phaseIndex];
    const auto neutralJointsVersionToUse = (neutralVersion == VersionForCalculation::LastClean)
                                               ? expression.neutralJointsVersion
                                               : expressionCalculationData.neutralJoints.size() - 1;
    const auto& jointDeltas = (deltasVersion == VersionForCalculation::LastClean) ? phase.lastCleanJoints : phase.joints;

    Vector<Joint> jointHierarchy{
        expressionCalculationData.getJointCount(),
        Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, memRes},
        memRes};
    assert(neutralJointsVersionToUse < expressionCalculationData.neutralJoints.size());
    JointHierarchy::clone(expressionCalculationData.neutralJoints[neutralJointsVersionToUse].data,
                          {jointHierarchy.data(), jointHierarchy.size()},
                          memRes);

    for (std::size_t jntIdx = 0u; jntIdx < jointDeltas.size(); jntIdx++) {
        const auto& expressionJointDelta = jointDeltas[jntIdx];
        auto& joint = jointHierarchy[jntIdx];
        applyDeltaToJoint(joint, expressionJointDelta.translation, expressionJointDelta.rotation, expressionJointDelta.scale);
    }
    return jointHierarchy;
}

constexpr std::uint16_t invalidMeshIndex = std::numeric_limits<std::uint16_t>::max();

inline std::uint16_t findMeshPosition(const RawExpression& expression, std::uint16_t meshIndex) {
    const auto& meshIndices = expression.meshIndices;
    auto meshIter = std::find(meshIndices.begin(), meshIndices.end(), meshIndex);
    if (meshIter == meshIndices.end()) {
        return invalidMeshIndex;
    }
    return static_cast<std::uint16_t>(std::distance(meshIndices.begin(), meshIter));
}

inline Vector<SplitMap> mergeSplitMaps(const ExpressionCalculationData& expressionCalculationData,
                                       ConstArrayView<std::uint16_t> splitMapIndices,
                                       MemoryResource* memRes) {
    const auto meshCount = expressionCalculationData.getMeshCount();
    Vector<SplitMap> mergedSplitMaps{memRes};
    mergedSplitMaps.reserve(meshCount);
    const auto invalidIndex = std::numeric_limits<std::uint16_t>::max();
    Vector<std::uint16_t> meshIndexToSplitMap{meshCount, invalidIndex, memRes};

    for (const std::uint16_t splitMapIndex : splitMapIndices) {
        assert(splitMapIndex < expressionCalculationData.splitMaps.size());
        const auto& srcSplitMap = expressionCalculationData.splitMaps[splitMapIndex];
        // we dont have a split map for this meshIndex so no point in merging it just copy
        if (meshIndexToSplitMap[srcSplitMap.meshIndex] == invalidIndex) {
            meshIndexToSplitMap[srcSplitMap.meshIndex] = static_cast<std::uint16_t>(mergedSplitMaps.size());
            mergedSplitMaps.push_back(srcSplitMap);
            continue;
        }
        auto& destSplitMap = mergedSplitMaps[meshIndexToSplitMap[srcSplitMap.meshIndex]];
        for (std::size_t i = 0; i < destSplitMap.weights.size(); i++) {
            destSplitMap.weights[i] *= srcSplitMap.weights[i];
        }
    }
    mergedSplitMaps.shrink_to_fit();
    return mergedSplitMaps;
}

inline bool isDeformationTypeOnly(const RawExpression& expression, DeformationType deformationType) {
    const auto deformationTypes = expression.deformationTypes;
    if (deformationTypes.size() == 0) {
        return false;
    }
    for (const auto type : deformationTypes) {
        // TODO: what if DeformationType::Unspecified?
        if (type != deformationType) {
            return false;
        }
    }
    return true;
}

inline bool isDeformationTypeOnly(std::uint16_t expressionIndex,
                                  const RigDefinitionReader* rdf,
                                  DeformationType deformationType) {
    const auto deformationTypes = rdf->getExpressionMeshDeformationTypes(expressionIndex);
    if (deformationTypes.size() == 0) {
        return false;
    }
    for (const auto type : deformationTypes) {
        // TODO: what if DeformationType::Unspecified?
        if (type != deformationType) {
            return false;
        }
    }
    return true;
}

inline bool checkDeformationTypeForAnyMesh(ConstArrayView<DeformationType> deformationTypes, DeformationType deformationType) {
    if (deformationTypes.size() == 0) {
        return false;
    }
    for (const auto type : deformationTypes) {
        if (type == deformationType) {
            return true;
        }
    }
    return false;
}

inline bool checkDeformationTypeForMesh(std::uint16_t meshIndex,
                                        ConstArrayView<DeformationType> deformationTypes,
                                        DeformationType deformationType) {
    if (deformationTypes.size() == 0) {
        return false;
    }
    if (meshIndex >= deformationTypes.size()) {
        return false;
    }
    return deformationTypes[meshIndex] == deformationType;
}

inline bool isDeformationType(const RawExpression& expression, DeformationType deformationType) {
    const auto deformationTypes = expression.deformationTypes;
    return checkDeformationTypeForAnyMesh(ConstArrayView<DeformationType>{deformationTypes}, deformationType);
}

inline bool isDeformationType(std::uint16_t meshIndex, const RawExpression& expression, DeformationType deformationType) {
    const auto deformationTypes = expression.deformationTypes;
    return checkDeformationTypeForMesh(meshIndex, ConstArrayView<DeformationType>{deformationTypes}, deformationType);
}

inline bool isDeformationType(std::uint16_t expressionIndex, const RigDefinitionReader* rdf, DeformationType deformationType) {
    const auto deformationTypes = rdf->getExpressionMeshDeformationTypes(expressionIndex);
    return checkDeformationTypeForAnyMesh(deformationTypes, deformationType);
}

inline bool isDeformationType(std::uint16_t meshIndex,
                              std::uint16_t expressionIndex,
                              const RigDefinitionReader* rdf,
                              DeformationType deformationType) {
    const auto deformationTypes = rdf->getExpressionMeshDeformationTypes(expressionIndex);
    return checkDeformationTypeForMesh(meshIndex, deformationTypes, deformationType);
}

inline void updateNeutralVersions(RawExpression& expression, ExpressionCalculationData& expressionCalculationData) {
    // TODO: Consider switching to shared_ptr, or creating our own implementation for reference counting, so we could avoid having
    // to store and update versions to use, and manually having to update expression count for a version.
    if (expression.neutralMeshesVersion != expressionCalculationData.neutralMeshes.back().version) {
        auto& prevNeutralMeshesExpressionCount =
            expressionCalculationData.neutralMeshes[expression.neutralMeshesVersion].expressionCount;
        prevNeutralMeshesExpressionCount--;
        auto& neutralMeshesExpressionCount = expressionCalculationData.neutralMeshes.back().expressionCount;
        neutralMeshesExpressionCount++;
        expression.neutralMeshesVersion = static_cast<std::uint16_t>(expressionCalculationData.neutralMeshes.size() - 1);
    }

    if (expression.neutralJointsVersion != expressionCalculationData.neutralJoints.back().version) {
        auto& prevNeutralJointsExpressionCount =
            expressionCalculationData.neutralJoints[expression.neutralJointsVersion].expressionCount;
        prevNeutralJointsExpressionCount--;
        auto& neutralJointsExpressionCount = expressionCalculationData.neutralJoints.back().expressionCount;
        neutralJointsExpressionCount++;
        expression.neutralJointsVersion = static_cast<std::uint16_t>(expressionCalculationData.neutralJoints.size() - 1);
    }

    if (expression.skinWeightsVersion != expressionCalculationData.skinWeights.back().version) {
        auto& prevSkinWeightsExpressionCount =
            expressionCalculationData.skinWeights[expression.skinWeightsVersion].expressionCount;
        prevSkinWeightsExpressionCount--;
        auto& skinWeightsExpressionCount = expressionCalculationData.skinWeights.back().expressionCount;
        skinWeightsExpressionCount++;
        expression.skinWeightsVersion = static_cast<std::uint16_t>(expressionCalculationData.skinWeights.size() - 1);
    }
}

inline void calculateSculpt(RawExpression& expression,
                            std::uint16_t phase,
                            std::uint16_t remappedMeshIndex,
                            ExpressionCalculationData& expressionCalculationData,
                            VersionForCalculation neutralVersion,
                            VersionForCalculation deltasVersion,
                            MemoryResource* memRes) {
    const std::uint16_t meshIndex = expression.meshIndices[remappedMeshIndex];
    const auto deformationType = expression.deformationTypes[remappedMeshIndex];
    if (deformationType == DeformationType::JointsOnly) {
        return;
    }
    assert(expression.phases[phase].sculpts.size() == expression.meshIndices.size());
    assert(expressionCalculationData.neutralMeshes.size() > 0);
    assert(expressionCalculationData.skinWeights.size() > 0);

    const auto neutralMeshesVersionToUse = (neutralVersion == VersionForCalculation::LastClean)
                                               ? expression.neutralMeshesVersion
                                               : expressionCalculationData.neutralMeshes.size() - 1;
    assert(neutralMeshesVersionToUse < expressionCalculationData.neutralMeshes.size());

    const auto skinWeightsVersionToUse = (neutralVersion == VersionForCalculation::LastClean)
                                             ? expression.skinWeightsVersion
                                             : expressionCalculationData.skinWeights.size() - 1;
    assert(skinWeightsVersionToUse < expressionCalculationData.skinWeights.size());

    auto& cbsDeltas = (deltasVersion == VersionForCalculation::LastClean)
                          ? expression.phases[phase].lastCleanCorrectiveBlendShapes
                          : expression.phases[phase].correctiveBlendShapes;

    Mesh sculpt{expressionCalculationData.neutralMeshes[neutralMeshesVersionToUse].data[meshIndex], memRes};

    if ((deformationType == DeformationType::JointsAndBlendShapes) || (deformationType == DeformationType::BlendShapesOnly)) {
        const auto& blendShape = cbsDeltas[remappedMeshIndex];
        const auto deltas = blendShape.getDeltas();
        const auto vertexIndices = blendShape.getVertexIndices();
        assert(blendShape.getMeshVertexCount() == sculpt.getVertexCount());
        BlendShapeDeformer bsDeformer{vertexIndices, deltas, 1.0f};
        bsDeformer.deform(sculpt);
    }

    if ((deformationType == DeformationType::JointsAndBlendShapes) || (deformationType == DeformationType::JointsOnly)) {
        const auto& neutralSkinWeights = expressionCalculationData.skinWeights[skinWeightsVersionToUse].data;
        assert(meshIndex < neutralSkinWeights.size());
        ConstArrayView<Vector<SkinWeightDeformer::Influence>> skinWeights{neutralSkinWeights[meshIndex]};
        Vector<Joint> jointHierarchy =
            makeJointHierarchy(expressionCalculationData, expression, phase, neutralVersion, deltasVersion, memRes);
        SkinWeightDeformer swDeformer{skinWeights, ArrayView<Joint>{jointHierarchy}};
        swDeformer.deform(sculpt);
    }

    expression.phases[phase].sculpts[remappedMeshIndex] = std::move(sculpt);
    if (deltasVersion == VersionForCalculation::Latest) {
        // TODO: What if deformationType is blendshapes only? Should we touch joints?
        expression.phases[phase].lastCleanJoints = expression.phases[phase].joints;
        expression.phases[phase].lastCleanCorrectiveBlendShapes = expression.phases[phase].correctiveBlendShapes;
    }
    if (neutralVersion == VersionForCalculation::Latest) {
        updateNeutralVersions(expression, expressionCalculationData);
    }
}

inline void calculateSculpts(RawExpression& expression,
                             std::uint16_t phase,
                             ExpressionCalculationData& expressionCalculationData,
                             VersionForCalculation neutralVersion,
                             VersionForCalculation deltasVersion,
                             MemoryResource* memRes) {
    for (std::size_t remappedMeshIndex = 0; remappedMeshIndex < expression.meshIndices.size(); ++remappedMeshIndex) {
        // TODO: Should we remove this condition? Do we just add a comment about it, or change function name?
        if (expression.phases[phase].sculpts[remappedMeshIndex].getVertexCount() == 0) {
            calculateSculpt(expression,
                            phase,
                            static_cast<std::uint16_t>(remappedMeshIndex),
                            expressionCalculationData,
                            neutralVersion,
                            deltasVersion,
                            memRes);
        }
    }
}

}  // namespace dnac2
