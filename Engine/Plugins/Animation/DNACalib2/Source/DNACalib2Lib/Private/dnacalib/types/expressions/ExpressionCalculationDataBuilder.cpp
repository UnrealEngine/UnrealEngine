// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/ExpressionCalculationDataBuilder.h"

#include "dnacalib/types/expressions/ExpressionCalculationData.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {
ExpressionCalculationDataBuilder::ExpressionCalculationDataBuilder(const RigDefinitionReader* rdf_,
                                                                   const Reader* dna_,
                                                                   MemoryResource* memRes_) :
    rdf{rdf_},
    dna{dna_},
    memRes{memRes_},
    expressionCalculationData{memRes_} {
    expressionCalculationData.neutralMeshes.resize(1);
    expressionCalculationData.neutralJoints.resize(1);
    expressionCalculationData.skinWeights.resize(1);
    expressionCalculationData.isUnitDegree = dna->getRotationUnit() == RotationUnit::degrees;
    expressionCalculationData.rotationSequence = dna->getRotationSequence();
    expressionCalculationData.rotationSigns = dna->getRotationSign();
}

void ExpressionCalculationDataBuilder::setNeutralMeshes() {
    const std::uint16_t meshCount = dna->getMeshCount();
    const auto expressionCount = rdf->getExpressionCount();
    expressionCalculationData.neutralMeshes[0] = {static_cast<std::uint16_t>(0u), expressionCount, Vector<Mesh>{memRes}};
    auto& neutralMeshes = expressionCalculationData.neutralMeshes[0].data;
    neutralMeshes.reserve(meshCount);

    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        const auto vertexXs = dna->getVertexPositionXs(meshIndex);
        const auto vertexYs = dna->getVertexPositionYs(meshIndex);
        const auto vertexZs = dna->getVertexPositionZs(meshIndex);
        const auto vertexCount = static_cast<std::uint32_t>(vertexXs.size());
        Vector<fvec3> vertices{memRes};
        vertices.reserve(vertexCount);
        for (std::uint32_t vertexIndex = 0; vertexIndex < vertexCount; vertexIndex++) {
            vertices.emplace_back(vertexXs[vertexIndex], vertexYs[vertexIndex], vertexZs[vertexIndex]);
        }
        neutralMeshes.emplace_back(std::move(vertices));
    }
}

void ExpressionCalculationDataBuilder::setNeutralJoints() {
    const std::uint16_t jointCount = dna->getJointCount();
    const auto expressionCount = rdf->getExpressionCount();
    expressionCalculationData.neutralJoints[0] = {static_cast<std::uint16_t>(0u), expressionCount, Vector<Joint>{memRes}};
    auto& neutralJoints = expressionCalculationData.neutralJoints[0].data;
    neutralJoints.reserve(jointCount);

    const auto translatonXs = dna->getNeutralJointTranslationXs();
    const auto translatonYs = dna->getNeutralJointTranslationYs();
    const auto translatonZs = dna->getNeutralJointTranslationZs();
    const auto rotationXs = dna->getNeutralJointRotationXs();
    const auto rotationYs = dna->getNeutralJointRotationYs();
    const auto rotationZs = dna->getNeutralJointRotationZs();

    for (std::uint16_t jointIndex = 0u; jointIndex < jointCount; jointIndex++) {
        std::uint16_t jointParentIndex = dna->getJointParentIndex(jointIndex);
        const fvec3 translation{translatonXs[jointIndex], translatonYs[jointIndex], translatonZs[jointIndex]};
        rad3 rotation;
        if (expressionCalculationData.isUnitDegree) {
            rotation = {rad{deg{rotationXs[jointIndex]}}, rad{deg{rotationYs[jointIndex]}}, rad{deg{rotationZs[jointIndex]}}};
        } else {
            rotation = {rad{rotationXs[jointIndex]}, rad{rotationYs[jointIndex]}, rad{rotationZs[jointIndex]}};
        }

        Joint* parent = nullptr;
        if (jointParentIndex != jointIndex) {
            assert(jointParentIndex < jointIndex);
            parent = &neutralJoints[jointParentIndex];
        } else {
            jointParentIndex = std::numeric_limits<std::uint16_t>::max();
        }
        neutralJoints.emplace_back(parent,
                                   jointParentIndex,
                                   translation,
                                   rotation,
                                   expressionCalculationData.rotationSequence,
                                   expressionCalculationData.rotationSigns);
        neutralJoints[jointIndex].setName(dna->getJointName(jointIndex).c_str());
    }
}

void ExpressionCalculationDataBuilder::setSkinWeights() {
    const std::uint16_t meshCount = dna->getMeshCount();
    const auto expressionCount = rdf->getExpressionCount();
    expressionCalculationData.skinWeights[0] = {static_cast<std::uint16_t>(0u),
                                                expressionCount,
                                                Vector<Matrix<SkinWeightDeformer::Influence>>{memRes}};
    auto& skinWeights = expressionCalculationData.skinWeights[0].data;
    skinWeights.resize(meshCount);
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        const std::uint32_t meshSkinWeightsCount = dna->getSkinWeightsCount(meshIndex);
        skinWeights[meshIndex].resize(meshSkinWeightsCount);
        for (std::uint32_t vertexIndex = 0; vertexIndex < meshSkinWeightsCount; vertexIndex++) {
            const auto jointIndices = dna->getSkinWeightsJointIndices(meshIndex, vertexIndex);
            const auto values = dna->getSkinWeightsValues(meshIndex, vertexIndex);

            skinWeights[meshIndex][vertexIndex].reserve(jointIndices.size());
            for (std::size_t i = 0; i < jointIndices.size(); i++) {
                skinWeights[meshIndex][vertexIndex].push_back({values[i], jointIndices[i]});
            }
        }
    }
}

void ExpressionCalculationDataBuilder::setSplitMaps() {
    const std::uint16_t splitMapCount = rdf->getSplitMapCount();
    expressionCalculationData.splitMaps.reserve(splitMapCount);
    for (std::uint16_t splitMapIndex = 0u; splitMapIndex < splitMapCount; splitMapIndex++) {
        const auto weights = rdf->getSplitMapWeights(splitMapIndex);
        const std::uint16_t meshIndex = rdf->getSplitMapMeshIndex(splitMapIndex);
        expressionCalculationData.splitMaps.emplace_back(meshIndex, weights);
    }
}

void ExpressionCalculationDataBuilder::setSplitJoints() {
    const std::uint16_t splitJointCount = rdf->getSplitJointsCount();
    expressionCalculationData.splitJoints.reserve(splitJointCount);
    const bool rdfIsUnitDegree = (rdf->getRotationUnit() == rdf::RotationUnit::degrees);
    for (std::uint16_t splitJointIndex = 0u; splitJointIndex < splitJointCount; splitJointIndex++) {
        const auto rotation = rdf->getSplitJointsRotation(splitJointIndex);
        const float multiplier = rdf->getSplitJointsMultiplier(splitJointIndex);
        const std::uint16_t jointGroupIndex = rdf->getSplitJointsJointGroupIndex(splitJointIndex);
        if (rdfIsUnitDegree) {
            expressionCalculationData.splitJoints.push_back(
                {jointGroupIndex, multiplier, rad3{rad{deg{rotation.x}}, rad{deg{rotation.y}}, rad{deg{rotation.z}}}});
        } else {
            expressionCalculationData.splitJoints.push_back(
                {jointGroupIndex, multiplier, rad3{rad{rotation.x}, rad{rotation.y}, rad{rotation.z}}});
        }
    }
}

void ExpressionCalculationDataBuilder::setJointGroups() {
    const std::uint16_t jointGroupCount = rdf->getJointGroupCount();
    expressionCalculationData.jointGroups.resize(jointGroupCount);
    for (std::uint16_t jointGroupIndex = 0u; jointGroupIndex < jointGroupCount; jointGroupIndex++) {
        const auto jointIndices = rdf->getJointGroupJointIndices(jointGroupIndex);
        expressionCalculationData.jointGroups[jointGroupIndex].assign(jointIndices.begin(), jointIndices.end());
    }
}

ExpressionCalculationData ExpressionCalculationDataBuilder::build() {
    return std::move(expressionCalculationData);
}

}  // namespace dnac2
