// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/ExpressionBuilder.h"

#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/types/expressions/RawCalculationData.h"

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

ExpressionBuilder::ExpressionBuilder(const RigDefinitionReader* rdf_, const Reader* dna_, MemoryResource* memRes_) :
    rdf{rdf_},
    dna{dna_},
    memRes{memRes_},
    expressions{rdf->getExpressionCount(), RawExpression{memRes_}, memRes_},
    isSparseDNA{true} {
}

void ExpressionBuilder::setIsSparseDNA(bool isSparse) {
    isSparseDNA = isSparse;
}

void ExpressionBuilder::setMetaData() {
    assert(expressions.size() == rdf->getExpressionCount());
    for (std::uint16_t expressionIndex = 0; expressionIndex < static_cast<std::uint16_t>(expressions.size()); ++expressionIndex) {
        expressions[expressionIndex].name = rdf->getExpressionName(expressionIndex);
        expressions[expressionIndex].controlIndex = rdf->getExpressionControlIndex(expressionIndex);
        expressions[expressionIndex].exportedToRig = rdf->getExpressionExportedToRig(expressionIndex);
        const auto affectedJoints = rdf->getJointIndicesAffectedByExpression(expressionIndex);
        expressions[expressionIndex].affectedJoints.assign(affectedJoints.begin(), affectedJoints.end());
    }
}

void ExpressionBuilder::setMeshIndices() {
    assert(expressions.size() == rdf->getExpressionCount());
    for (std::uint16_t expressionIndex = 0; expressionIndex < static_cast<std::uint16_t>(expressions.size()); ++expressionIndex) {
        const auto meshIndices = rdf->getExpressionMeshIndices(expressionIndex);
        expressions[expressionIndex].meshIndices.assign(meshIndices.begin(), meshIndices.end());
    }
}

void ExpressionBuilder::setDeformationTypes() {
    assert(expressions.size() == rdf->getExpressionCount());
    for (std::uint16_t expressionIndex = 0; expressionIndex < static_cast<std::uint16_t>(expressions.size()); ++expressionIndex) {
        const auto deformationTypes = rdf->getExpressionMeshDeformationTypes(expressionIndex);
        expressions[expressionIndex].deformationTypes.assign(deformationTypes.begin(), deformationTypes.end());
    }
}

void ExpressionBuilder::setJointsAndCbs() {
    assert(expressions.size() == rdf->getExpressionCount());

    std::uint16_t allExpressionPhaseCount = {};
    for (std::uint16_t expressionIndex = 0; expressionIndex < static_cast<std::uint16_t>(expressions.size()); ++expressionIndex) {
        const auto phaseCount = rdf->getExpressionPhaseCount(expressionIndex);
        allExpressionPhaseCount = static_cast<std::uint16_t>(allExpressionPhaseCount + phaseCount);
    }

    for (std::uint16_t expressionIndex = 0; expressionIndex < static_cast<std::uint16_t>(expressions.size()); ++expressionIndex) {
        const auto phaseCount = rdf->getExpressionPhaseCount(expressionIndex);
        expressions[expressionIndex].phases.resize(phaseCount);
        for (std::uint16_t phaseIndex = {}; phaseIndex < phaseCount; ++phaseIndex) {
            setJointDeltas(expressionIndex, phaseIndex, allExpressionPhaseCount);
            setCbs(expressionIndex, phaseIndex);
            setSculpts(expressionIndex, phaseIndex);
            expressions[expressionIndex].phases[phaseIndex].lastCleanJoints =
                expressions[expressionIndex].phases[phaseIndex].joints;
            expressions[expressionIndex].phases[phaseIndex].lastCleanCorrectiveBlendShapes =
                expressions[expressionIndex].phases[phaseIndex].correctiveBlendShapes;
        }
    }
}

Vector<RawExpression> ExpressionBuilder::build() {
    return std::move(expressions);
}

void ExpressionBuilder::setJointDeltas(std::uint16_t expressionIndex,
                                       std::uint16_t phaseIndex,
                                       std::uint16_t allExpressionPhaseCount) {
    assert(expressions.size() == rdf->getExpressionCount());
    assert(expressionIndex < expressions.size());
    assert(phaseIndex < expressions[expressionIndex].phases.size());
    if (isDeformationTypeOnly(expressionIndex, rdf, DeformationType::BlendShapesOnly)) {
        return;
    }

    const auto jointCount = dna->getJointCount();
    expressions[expressionIndex].phases[phaseIndex].joints.clear();
    expressions[expressionIndex].phases[phaseIndex].joints.resize(jointCount);

    const auto jointGroupCount = dna->getJointGroupCount();
    const bool isUnitDegree = dna->getRotationUnit() == RotationUnit::degrees;

    for (std::uint16_t jointGroupIndex = 0u; jointGroupIndex < jointGroupCount; ++jointGroupIndex) {
        const auto values = dna->getJointGroupValues(jointGroupIndex);
        const auto outputIndices = dna->getJointGroupOutputIndices(jointGroupIndex);
        const auto inputIndices = dna->getJointGroupInputIndices(jointGroupIndex);
        const auto rowCount = outputIndices.size();

        auto unpackColumn = [&](std::uint32_t column, std::uint32_t columnCount) {
            auto& phase = expressions[expressionIndex].phases[phaseIndex];
            for (std::size_t row = 0; row < rowCount; ++row) {
                const auto value = values[row * columnCount + column];
                const auto jointIdx = outputIndices[row] / 9u;
                const auto attrIndexInJoint = outputIndices[row] % 9u;
                switch (attrIndexInJoint) {
                case 0:
                    phase.joints[jointIdx].translation[0] = value;
                    break;
                case 1:
                    phase.joints[jointIdx].translation[1] = value;
                    break;
                case 2:
                    phase.joints[jointIdx].translation[2] = value;
                    break;
                case 3:
                    if (isUnitDegree) {
                        phase.joints[jointIdx].rotation[0] = rad{deg{value}};
                    } else {
                        phase.joints[jointIdx].rotation[0] = rad{value};
                    }
                    break;
                case 4:
                    if (isUnitDegree) {
                        phase.joints[jointIdx].rotation[1] = rad{deg{value}};
                    } else {
                        phase.joints[jointIdx].rotation[1] = rad{value};
                    }
                    break;
                case 5:
                    if (isUnitDegree) {
                        phase.joints[jointIdx].rotation[2] = rad{deg{value}};
                    } else {
                        phase.joints[jointIdx].rotation[2] = rad{value};
                    }
                    break;
                case 6:
                    phase.joints[jointIdx].scale[0] = value;
                    break;
                case 7:
                    phase.joints[jointIdx].scale[1] = value;
                    break;
                case 8:
                    phase.joints[jointIdx].scale[2] = value;
                    break;
                }
            }
        };

        if (isSparseDNA) {
            const std::uint16_t ctrlIdx = rdf->getExpressionControlIndex(expressionIndex);
            const auto columnCount = static_cast<std::uint32_t>(inputIndices.size());
            for (std::uint32_t column = 0; column < columnCount; ++column) {
                if (inputIndices[column] == ctrlIdx) {
                    unpackColumn(column, columnCount);
                    break;
                }
            }
        } else {
            // In dense form (such as when deserializing Rig instance), each expression index has its own column in all joint
            // groups
            unpackColumn(static_cast<std::uint32_t>(expressionIndex + phaseIndex), allExpressionPhaseCount);
        }
    }
}

void ExpressionBuilder::setCbs(std::uint16_t expressionIndex, std::uint16_t phaseIndex) {
    assert(expressions.size() == rdf->getExpressionCount());
    assert(expressionIndex < expressions.size());
    assert(phaseIndex < expressions[expressionIndex].phases.size());
    if (isDeformationTypeOnly(expressionIndex, rdf, DeformationType::JointsOnly)) {
        return;
    }

    const auto expressionName = rdf->getExpressionName(expressionIndex);
    const auto meshIndices = rdf->getExpressionMeshIndices(expressionIndex);
    const auto meshCount = meshIndices.size();
    expressions[expressionIndex].phases[phaseIndex].correctiveBlendShapes.clear();
    expressions[expressionIndex].phases[phaseIndex].correctiveBlendShapes.resize(meshCount);

    const auto deformationTypes = rdf->getExpressionMeshDeformationTypes(expressionIndex);

    std::uint16_t remappedMeshIndex = 0;
    for (const auto meshIndex : meshIndices) {
        if (deformationTypes[remappedMeshIndex] == DeformationType::JointsOnly) {
            remappedMeshIndex++;
            continue;
        }
        const auto vertexCount = dna->getVertexPositionCount(meshIndex);

        // In dense form (such as when deserializing Rig instance) each expression index is used as blend shape target index in
        // all meshes
        auto blendShapeTargetIndex = static_cast<std::uint16_t>(expressionIndex + phaseIndex);
        if (isSparseDNA) {
            const auto blendShapeChannelIndex =
                findBlendShapeChannelIndexByName({expressionName.data(), expressionName.size()}, dna);
            if (blendShapeChannelIndex == std::numeric_limits<std::uint16_t>::max()) {
                expressions[expressionIndex].phases[phaseIndex].correctiveBlendShapes[remappedMeshIndex] = {vertexCount, memRes};
                remappedMeshIndex++;
                continue;
            }
            blendShapeTargetIndex = findBlendShapeTargetIndexByChannelIndex(meshIndex, blendShapeChannelIndex, dna);
        }

        const auto vertexIndices = dna->getBlendShapeTargetVertexIndices(meshIndex, blendShapeTargetIndex);
        const auto deltaXs = dna->getBlendShapeTargetDeltaXs(meshIndex, blendShapeTargetIndex);
        const auto deltaYs = dna->getBlendShapeTargetDeltaYs(meshIndex, blendShapeTargetIndex);
        const auto deltaZs = dna->getBlendShapeTargetDeltaZs(meshIndex, blendShapeTargetIndex);

        CorrectiveBlendShape cbs{vertexIndices, deltaXs, deltaYs, deltaZs, vertexCount, memRes};
        expressions[expressionIndex].phases[phaseIndex].correctiveBlendShapes[remappedMeshIndex] = std::move(cbs);

        remappedMeshIndex++;
    }
}

void ExpressionBuilder::setSculpts(std::uint16_t expressionIndex, std::uint16_t phaseIndex) {
    assert(expressions.size() == rdf->getExpressionCount());
    assert(expressionIndex < expressions.size());
    assert(phaseIndex < expressions[expressionIndex].phases.size());

    const auto meshIndices = rdf->getExpressionMeshIndices(expressionIndex);
    const auto meshCount = meshIndices.size();

    expressions[expressionIndex].phases[phaseIndex].sculpts.clear();
    expressions[expressionIndex].phases[phaseIndex].sculpts.resize(meshCount);
}

}  // namespace dnac2
