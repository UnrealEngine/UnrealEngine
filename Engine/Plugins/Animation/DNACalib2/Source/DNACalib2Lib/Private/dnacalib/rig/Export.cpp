// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/rig/Export.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"
#include "dnacalib/dna/DNACalibDNAReaderImpl.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/utils/Extd.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#if defined(_MSC_VER) && !defined(__clang__) && (_MSC_VER < 1938) && (_MSC_VER >= 1900) && (__cplusplus >= 202002L)
    #include <span>
#endif
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace consts {

static constexpr std::uint16_t jointAttrCount = 9u;

}  // namespace consts

template<class TIterator, class T>
inline std::size_t findIndex(TIterator begin, TIterator end, T value) {
    const auto it = std::find(begin, end, value);
    if (it != end) {
        return static_cast<std::size_t>(std::distance(begin, it));
    }
    return std::numeric_limits<std::size_t>::max();
}

static void copyStaticData(const ExpressionCalculationData& expressionCalculationData, DNACalibDNAReaderImpl* output) {
    if (!expressionCalculationData.neutralJoints.empty()) {
        const auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;
        for (std::uint16_t jointIndex = {}; jointIndex < expressionCalculationData.getJointCount(); ++jointIndex) {
            const auto& joint = neutralJoints[jointIndex];
            const auto& translation = joint.getTranslation();
            const auto& rotation = joint.getOrient();
            output->setNeutralJointTranslation(jointIndex, Vector3{translation[0], translation[1], translation[2]});
            if (output->getRotationUnit() == RotationUnit::degrees) {
                output->setNeutralJointRotation(jointIndex,
                                                Vector3{deg{rotation[0]}.value, deg{rotation[1]}.value, deg{rotation[2]}.value});
            } else {
                output->setNeutralJointRotation(jointIndex, Vector3{rotation[0].value, rotation[1].value, rotation[2].value});
            }
        }
    }
    if (!expressionCalculationData.neutralMeshes.empty()) {
        const auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        for (std::uint16_t meshIndex = {}; meshIndex < expressionCalculationData.getMeshCount(); ++meshIndex) {
            const auto& mesh = neutralMeshes[meshIndex];
            const auto vertexCount = mesh.getVertexCount();
            RawVector3Vector positions{vertexCount, 0.0f, output->getMemoryResource()};
            for (std::uint32_t vertexIndex = {}; vertexIndex < vertexCount; ++vertexIndex) {
                positions.xs[vertexIndex] = mesh[vertexIndex][0];
                positions.ys[vertexIndex] = mesh[vertexIndex][1];
                positions.zs[vertexIndex] = mesh[vertexIndex][2];
            }
            output->setVertexPositions(meshIndex, std::move(positions));
        }
    }
    if (!expressionCalculationData.skinWeights.empty()) {
        const auto& neutralSkinWeights = expressionCalculationData.skinWeights.back().data;
        for (std::size_t meshIndex = {}; meshIndex < neutralSkinWeights.size(); ++meshIndex) {
            for (std::size_t vertexIndex = {}; vertexIndex < neutralSkinWeights[meshIndex].size(); ++vertexIndex) {
                const auto& skinWeights = neutralSkinWeights[meshIndex][vertexIndex];
                DynArray<std::uint16_t> jointIndices{skinWeights.size(), {}, output->getMemoryResource()};
                AlignedDynArray<float> weights{skinWeights.size(), {}, output->getMemoryResource()};
                for (std::size_t i = {}; i < skinWeights.size(); ++i) {
                    jointIndices[i] = skinWeights[i].jointIndex;
                    weights[i] = skinWeights[i].weight;
                }
                output->setSkinWeightsJointIndices(static_cast<std::uint16_t>(meshIndex),
                                                   static_cast<std::uint32_t>(vertexIndex),
                                                   std::move(jointIndices));
                output->setSkinWeightsValues(static_cast<std::uint16_t>(meshIndex),
                                             static_cast<std::uint32_t>(vertexIndex),
                                             std::move(weights));
            }
        }
    }
}

static void recomputeJointGroupLODs(const Reader* dna, RawJointGroup& outJointGroup) {
    const auto lodCount = dna->getLODCount();
    outJointGroup.lods.resize(lodCount);
    for (std::uint16_t lod = {}; lod < lodCount; ++lod) {
        const auto jointIndices = dna->getJointIndicesForLOD(lod);
        const auto belongsToLOD = [jointIndices, &outJointGroup](std::uint16_t rowIndex) {
            const auto outputIndex = outJointGroup.outputIndices[rowIndex];
            const auto jointIndex = outputIndex / consts::jointAttrCount;
            return (std::find(jointIndices.begin(), jointIndices.end(), jointIndex) != jointIndices.end());
        };

        std::uint16_t rowIndex = {};
        while ((rowIndex < static_cast<std::uint16_t>(outJointGroup.outputIndices.size())) && belongsToLOD(rowIndex)) {
            ++rowIndex;
        }
        outJointGroup.lods[lod] = rowIndex;
    }
}

static void initJointGroup(const RigDefinitionReader* rdf,
                           const Reader* dna,
                           std::uint16_t jointGroupIndex,
                           RawJointGroup& outJointGroup) {
    const auto inputIndices = dna->getJointGroupInputIndices(jointGroupIndex);
    const auto jointIndices = rdf->getDNAJointGroupJointIndices(jointGroupIndex);
    const auto maxOutputCount = jointIndices.size() * consts::jointAttrCount;
    outJointGroup.jointIndices.assign(jointIndices.begin(), jointIndices.end());
    outJointGroup.inputIndices.assign(inputIndices.begin(), inputIndices.end());
    outJointGroup.values.resize(outJointGroup.inputIndices.size() * maxOutputCount);
    outJointGroup.outputIndices.resize_uninitialized(maxOutputCount);
    // Fill output indices with all possible indices for this joint group
    std::size_t rowIndex = {};
    for (const auto jointIndex : outJointGroup.jointIndices) {
        for (std::uint16_t attrIndex = 0u; attrIndex < consts::jointAttrCount; ++attrIndex) {
            const auto outputIndex = static_cast<std::uint16_t>(jointIndex * consts::jointAttrCount + attrIndex);
            outJointGroup.outputIndices[rowIndex + attrIndex] = outputIndex;
        }
        rowIndex += consts::jointAttrCount;
    }
}

static Vector<RawJointGroup> createOutputJointGroups(const RigDefinitionReader* rdf, DNACalibDNAReaderImpl* dna) {
    MemoryResource* memRes = dna->getMemoryResource();
    Vector<RawJointGroup> outputJointGroups{dna->getJointGroupCount(), RawJointGroup{memRes}, memRes};

    for (std::size_t jointGroupIndex = {}; jointGroupIndex < outputJointGroups.size(); ++jointGroupIndex) {
        initJointGroup(rdf, dna, static_cast<std::uint16_t>(jointGroupIndex), outputJointGroups[jointGroupIndex]);
    }

    return outputJointGroups;
}

static Matrix<std::uint16_t> createExpressionJointGroupMapping(DNACalibDNAReaderImpl* reader) {
    const auto rawControlCount = static_cast<std::uint32_t>(reader->getRawControlCount());
    const auto psdControlCount = static_cast<std::uint32_t>(reader->getPSDCount());
    const auto mlControlCount = static_cast<std::uint32_t>(reader->getMLControlCount());
    const auto rbfControlCount = static_cast<std::uint32_t>(reader->getRBFPoseControlCount());
    const auto inputCount = static_cast<std::uint16_t>(rawControlCount + psdControlCount + mlControlCount + rbfControlCount);
    Matrix<std::uint16_t> mapping{inputCount, {}, reader->getMemoryResource()};

    for (std::uint16_t jointGroupIndex = {}; jointGroupIndex < reader->getJointGroupCount(); ++jointGroupIndex) {
        // Set up cached mapping of affected joint groups for each expression
        for (const auto input : reader->getJointGroupInputIndices(jointGroupIndex)) {
            mapping[input].push_back(jointGroupIndex);
        }
    }

    return mapping;
}

static JointTransformationRad pruneJointDelta(const JointTransformationRad& delta,
                                              float translationThreshold,
                                              float rotationThreshold,
                                              float scaleThreshold) {
    JointTransformationRad prunedDelta;
    for (std::size_t i = 0; i < 3; ++i) {
        prunedDelta.translation[i] = (std::fabs(delta.translation[i]) < translationThreshold ? 0.0f : delta.translation[i]);
        prunedDelta.rotation[i].value = (std::fabs(delta.rotation[i].value) < rotationThreshold ? 0.0f : delta.rotation[i].value);
        prunedDelta.scale[i] = (std::fabs(delta.scale[i]) < scaleThreshold ? 0.0f : delta.scale[i]);
    }
    return prunedDelta;
}

static void exportJointGroup(const RawExpression::Phase& phase,
                             std::uint16_t controlIndex,
                             RawJointGroup& outJointGroup,
                             float translationThreshold,
                             float rotationThreshold,
                             float scaleThreshold,
                             bool isUnitDegree) {
    const auto columnCount = static_cast<std::uint16_t>(outJointGroup.inputIndices.size());
    const auto columnIndex = findIndex(outJointGroup.inputIndices.begin(), outJointGroup.inputIndices.end(), controlIndex);
    assert(columnIndex < columnCount);
    for (std::size_t rowIndex = {}; rowIndex < outJointGroup.outputIndices.size(); rowIndex += consts::jointAttrCount) {
        const auto jointIndex = static_cast<std::uint16_t>(outJointGroup.outputIndices[rowIndex] / consts::jointAttrCount);
        assert(jointIndex < phase.joints.size());
        const auto delta = pruneJointDelta(phase.joints[jointIndex], translationThreshold, rotationThreshold, scaleThreshold);
        outJointGroup.values[(0u + rowIndex) * columnCount + columnIndex] = delta.translation[0];
        outJointGroup.values[(1u + rowIndex) * columnCount + columnIndex] = delta.translation[1];
        outJointGroup.values[(2u + rowIndex) * columnCount + columnIndex] = delta.translation[2];
        if (isUnitDegree) {
            outJointGroup.values[(3u + rowIndex) * columnCount + columnIndex] = deg{delta.rotation[0]}.value;
            outJointGroup.values[(4u + rowIndex) * columnCount + columnIndex] = deg{delta.rotation[1]}.value;
            outJointGroup.values[(5u + rowIndex) * columnCount + columnIndex] = deg{delta.rotation[2]}.value;
        } else {
            outJointGroup.values[(3u + rowIndex) * columnCount + columnIndex] = delta.rotation[0].value;
            outJointGroup.values[(4u + rowIndex) * columnCount + columnIndex] = delta.rotation[1].value;
            outJointGroup.values[(5u + rowIndex) * columnCount + columnIndex] = delta.rotation[2].value;
        }
        outJointGroup.values[(6u + rowIndex) * columnCount + columnIndex] = delta.scale[0];
        outJointGroup.values[(7u + rowIndex) * columnCount + columnIndex] = delta.scale[1];
        outJointGroup.values[(8u + rowIndex) * columnCount + columnIndex] = delta.scale[2];
    }
}

static void sparsifyJointGroup(RawJointGroup& outJointGroup) {
    const auto columnCount = outJointGroup.inputIndices.size();
    const auto rowCount = outJointGroup.outputIndices.size();
    const auto isNonZero = [](float value) { return value != 0.0f; };
    std::size_t dstRowIndex = {};
    for (std::size_t srcRowIndex = {}; srcRowIndex < rowCount; ++srcRowIndex) {
        const auto pRowStart = outJointGroup.values.data() + (srcRowIndex * columnCount);
        if (std::any_of(pRowStart, pRowStart + columnCount, isNonZero)) {
#if defined(_MSC_VER) && !defined(__clang__) && (_MSC_VER < 1938)
            if (columnCount != 0ul) {
    #if (_MSC_VER >= 1900) && (__cplusplus >= 202002L)
                std::copy_n(pRowStart,
                            columnCount,
                            std::span{outJointGroup.values.data() + (dstRowIndex * columnCount), columnCount}.begin());
    #else
                std::copy_n(
                    pRowStart,
                    columnCount,
                    stdext::make_checked_array_iterator(outJointGroup.values.data() + (dstRowIndex * columnCount), columnCount));
    #endif
            }
#else
            std::copy_n(pRowStart, columnCount, outJointGroup.values.data() + (dstRowIndex * columnCount));
#endif
            outJointGroup.outputIndices[dstRowIndex] = outJointGroup.outputIndices[srcRowIndex];
            ++dstRowIndex;
        }
    }
    outJointGroup.outputIndices.resize(dstRowIndex);
    outJointGroup.values.resize(dstRowIndex * columnCount);
}

static void exportBlendShapeTarget(std::uint16_t blendShapeChannelIndex,
                                   const CorrectiveBlendShape& blendShape,
                                   RawBlendShapeTarget& outputBlendShapeTarget) {
    const auto vertexDeltas = blendShape.getDeltas();
    const auto vertexIndices = blendShape.getVertexIndices();
    outputBlendShapeTarget.blendShapeChannelIndex = blendShapeChannelIndex;
    outputBlendShapeTarget.deltas.resize(vertexDeltas.size());
    outputBlendShapeTarget.vertexIndices.resize(vertexDeltas.size());
    for (std::size_t deltaIndex = {}; deltaIndex < vertexDeltas.size(); ++deltaIndex) {
        outputBlendShapeTarget.deltas.xs[deltaIndex] = vertexDeltas[deltaIndex][0];
        outputBlendShapeTarget.deltas.ys[deltaIndex] = vertexDeltas[deltaIndex][1];
        outputBlendShapeTarget.deltas.zs[deltaIndex] = vertexDeltas[deltaIndex][2];
        outputBlendShapeTarget.vertexIndices[deltaIndex] = vertexIndices[deltaIndex];
    }
}

DNAExporter::DNAExporter() :
    jointTranslationThreshold{},
    jointRotationThreshold{},
    jointScaleThreshold{},
    blendShapeDeltaThreshold{} {
}

DNAExporter::DNAExporter(float jointTranslationThreshold_,
                         float jointRotationThreshold_,
                         float jointScaleThreshold_,
                         float blendShapeDeltaThreshold_) :
    jointTranslationThreshold{jointTranslationThreshold_},
    jointRotationThreshold{jointRotationThreshold_},
    jointScaleThreshold{jointScaleThreshold_},
    blendShapeDeltaThreshold{blendShapeDeltaThreshold_} {
}

void DNAExporter::setJointTranslationPruningThreshold(float threshold) {
    jointTranslationThreshold = threshold;
}

void DNAExporter::setJointRotationPruningThreshold(float threshold) {
    jointRotationThreshold = threshold;
}

void DNAExporter::setJointScalePruningThreshold(float threshold) {
    jointScaleThreshold = threshold;
}

void DNAExporter::setBlendShapeDeltaPruningThreshold(float threshold) {
    blendShapeDeltaThreshold = threshold;
}

void DNAExporter::exportExpressions(const ExpressionCalculationData& expressionCalculationData,
                                    ConstArrayView<RawExpression> expressions,
                                    const RigDefinitionReader* rdf,
                                    DNACalibDNAReaderImpl* output) const {
    copyStaticData(expressionCalculationData, output);

    auto outputJointGroups = createOutputJointGroups(rdf, output);
    const auto expressionJointGroupMap = createExpressionJointGroupMapping(output);

    for (const auto& expr : expressions) {
        if (expr.exportedToRig && (expr.phases.size() == 1ul)) {
            const auto& affectedJointGroups = expressionJointGroupMap[expr.controlIndex];
            for (const auto jointGroupIndex : affectedJointGroups) {
                exportJointGroup(expr.phases.front(),
                                 expr.controlIndex,
                                 outputJointGroups[jointGroupIndex],
                                 jointTranslationThreshold,
                                 jointRotationThreshold,
                                 jointScaleThreshold,
                                 output->getRotationUnit() == RotationUnit::degrees);
            }

            for (std::size_t i = {}; i < expr.meshIndices.size(); ++i) {
                if (expr.deformationTypes[i] == DeformationType::JointsOnly) {
                    continue;
                }

                const auto meshIndex = expr.meshIndices[i];
                const auto blendShapeChannelIndex =
                    findBlendShapeChannelIndexByName({expr.name.data(), expr.name.size()}, output);
                if (blendShapeChannelIndex == std::numeric_limits<std::uint16_t>::max()) {
                    continue;
                }

                const auto blendShapeTargetIndex =
                    findBlendShapeTargetIndexByChannelIndex(meshIndex, blendShapeChannelIndex, output);
                assert(blendShapeTargetIndex != std::numeric_limits<std::uint16_t>::max());
                RawBlendShapeTarget outputBlendShapeTarget{output->getMemoryResource()};
                exportBlendShapeTarget(blendShapeChannelIndex,
                                       expr.phases.front().correctiveBlendShapes[i],
                                       outputBlendShapeTarget);
                output->setBlendShapeTarget(meshIndex, blendShapeTargetIndex, std::move(outputBlendShapeTarget));
            }
        }
    }

    for (std::size_t jointGroupIndex = {}; jointGroupIndex < outputJointGroups.size(); ++jointGroupIndex) {
        auto& jointGroup = outputJointGroups[jointGroupIndex];
        sparsifyJointGroup(jointGroup);
        recomputeJointGroupLODs(output, jointGroup);
        output->setJointGroup(static_cast<std::uint16_t>(jointGroupIndex), std::move(jointGroup));
    }
    output->pruneBlendShapeTargets(blendShapeDeltaThreshold);
}

}  // namespace dnac2
