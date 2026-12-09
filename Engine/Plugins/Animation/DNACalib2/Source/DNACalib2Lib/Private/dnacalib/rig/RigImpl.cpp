// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/rig/RigImpl.h"

#include "dnacalib/CommandImplBase.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"
#include "dnacalib/dna/DNACalibDNAReaderImpl.h"
#include "dnacalib/rig/Export.h"
#include "dnacalib/rig/ExpressionDirtiness.h"
#include "dnacalib/rig/ModifiedDataType.h"
#include "dnacalib/rig/RigCache.h"
#include "dnacalib/rig/RigValidator.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/JointTransformation.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/BlendShapeDeformer.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/ExpressionBuilder.h"
#include "dnacalib/types/expressions/ExpressionCalculationDataBuilder.h"
#include "dnacalib/types/expressions/ExpressionTree.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/utils/Algorithm.h"
#include "dnacalib/utils/FormatString.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <numeric>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

constexpr std::size_t jointAttrCount = 9ul;
constexpr std::size_t txOffset = 0ul;
constexpr std::size_t tyOffset = 1ul;
constexpr std::size_t tzOffset = 2ul;
constexpr std::size_t rxOffset = 3ul;
constexpr std::size_t ryOffset = 4ul;
constexpr std::size_t rzOffset = 5ul;
constexpr std::size_t sxOffset = 6ul;
constexpr std::size_t syOffset = 7ul;
constexpr std::size_t szOffset = 8ul;

constexpr float defaultJointPruningThreshold = 0.000001f;
constexpr float defaultBlendShapePruningThreshold = 0.0f;

dnac2::Vector<dnac2::RawExpression> getRawExpressions(const RigDefinitionReader* rdf,
                                                      const Reader* dna,
                                                      bool isSparseDNA,
                                                      MemoryResource* memRes) {
    dnac2::ExpressionBuilder builder{rdf, dna, memRes};
    builder.setIsSparseDNA(isSparseDNA);
    builder.setMetaData();
    builder.setMeshIndices();
    builder.setDeformationTypes();
    builder.setJointsAndCbs();
    return builder.build();
}

dnac2::ExpressionCalculationData getExpressionCalculationData(const RigDefinitionReader* rdf,
                                                              const Reader* dna,
                                                              MemoryResource* memRes) {
    dnac2::ExpressionCalculationDataBuilder builder{rdf, dna, memRes};
    builder.setNeutralMeshes();
    builder.setNeutralJoints();
    builder.setSkinWeights();
    builder.setSplitMaps();
    builder.setSplitJoints();
    builder.setJointGroups();
    return builder.build();
}

}  // namespace

const sc::StatusCode Rig::InvalidArgumentError{3001, "%s"};
const sc::StatusCode Rig::IncompatibleRDFAndDNAError{3003, "%s"};
const sc::StatusCode Rig::ExpressionIndexOutOfBounds{3004, "%s"};
const sc::StatusCode Rig::MaximumInfluencePerVertexError{3007, "%s"};
const sc::StatusCode Rig::NegativeSkinWeightValuesError{3008, "%s"};
const sc::StatusCode Rig::RigDefinitionReaderIsNull{3009, "%s"};
const sc::StatusCode Rig::DNAReaderIsNull{3010, "%s"};
const sc::StatusCode Rig::InvalidRDFCoordinateSystem{3011, "%s"};
const sc::StatusCode Rig::InvalidDNACoordinateSystem{3012, "%s"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider RigImpl::status{InvalidArgumentError,
                                   IncompatibleRDFAndDNAError,
                                   ExpressionIndexOutOfBounds,
                                   MaximumInfluencePerVertexError,
                                   NegativeSkinWeightValuesError,
                                   RigDefinitionReaderIsNull,
                                   DNAReaderIsNull,
                                   InvalidRDFCoordinateSystem,
                                   InvalidDNACoordinateSystem};
#pragma clang diagnostic pop

Rig::~Rig() = default;

Rig* Rig::create(const RigDefinitionReader* rdfReader, const Reader* dnaReader, MemoryResource* memRes) {
    if (!RigValidator::validateCompatibility(rdfReader, dnaReader, memRes)) {
        return nullptr;
    }
    PolyAllocator<RigImpl> alloc{memRes};
    return alloc.newObject(rdfReader, dnaReader, memRes);
}

void Rig::destroy(Rig* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto ptr = static_cast<RigImpl*>(instance);
    PolyAllocator<RigImpl> alloc{ptr->getMemoryResource()};
    alloc.deleteObject(ptr);
}

RigImpl::RigImpl(const RigDefinitionReader* rdfReader_, const Reader* dnaReader_, MemoryResource* memRes_) :
    memRes{memRes_},
    rdfReader{rdfReader_},
    dnaReader{dnaReader_},
    rawExpressions{memRes},
    cache{memRes},
    expressionCalculationData{memRes},
    expressionTree{makeScoped<ExpressionTree>(rdfReader, memRes)},
    exporter{defaultJointPruningThreshold,
             defaultJointPruningThreshold,
             defaultJointPruningThreshold,
             defaultBlendShapePruningThreshold} {
    rawExpressions = getRawExpressions(rdfReader, dnaReader, true, memRes);
    cache.expressions.resize(rawExpressions.size(), ExpressionCache{memRes});
    for (std::size_t expressionIndex = {}; expressionIndex < rawExpressions.size(); ++expressionIndex) {
        cache.expressions[expressionIndex].phases.resize(rawExpressions[expressionIndex].phases.size(),
                                                         ExpressionCache::Phase{memRes});
    }
    expressionCalculationData = getExpressionCalculationData(rdfReader, dnaReader, memRes);
    expressionTree->evaluateReverse(expressionCalculationData, ArrayView<RawExpression>{rawExpressions});
}

std::uint16_t RigImpl::findRemappedMeshIndex(const RawExpression& expression, std::uint16_t meshIndex) const {
    const std::uint16_t meshPos = findMeshPosition(expression, meshIndex);
    if (meshPos == invalidMeshIndex) {
        const auto message = formatString(memRes, "Invalid mesh index specified: %hu.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
    }
    return meshPos;
}

std::uint32_t RigImpl::getVertexCount(std::uint16_t meshIndex) const {
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }
    return expressionCalculationData.neutralMeshes.back().data[meshIndex].getVertexCount();
}

ConstArrayView<fvec3> RigImpl::getSculpt(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t meshIndex) {
    status.reset();
    // TODO: Should we return if deformationType is JointsOnly?
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto remappedMeshIndex = findRemappedMeshIndex(expression, meshIndex);
    if (remappedMeshIndex == invalidMeshIndex) {
        return {};
    }

    assert(remappedMeshIndex < expression.phases[phase].sculpts.size());
    const auto& sculpt = expression.phases[phase].sculpts[remappedMeshIndex];
    return {sculpt.data(), sculpt.getVertexCount()};
}

void RigImpl::setSculpt(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t meshIndex, Mesh&& mesh) {
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto remappedMeshIndex = findRemappedMeshIndex(expression, meshIndex);
    if (remappedMeshIndex == invalidMeshIndex) {
        return;
    }

    if ((mesh.getVertexCount() == 0u) && (expression.deformationTypes[remappedMeshIndex] == DeformationType::JointsOnly)) {
        // Do not report error, but also no need to do anything - this is a pipeline API behavior wish
        return;
    }

    const std::size_t vertexCount = getVertexCount(meshIndex);
    if (mesh.getVertexCount() != vertexCount) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of vertices (%zu) does not match the expected number of vertices (%zu).",
                         mesh.getVertexCount(),
                         vertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    assert(expression.phases[phase].sculpts.size() == expression.meshIndices.size());
    expression.phases[phase].sculpts[remappedMeshIndex] = std::move(mesh);
    const auto hasBlendShapes = [this, meshIndex](const RawExpression& expr) {
        const auto remappedIndex = findRemappedMeshIndex(expr, meshIndex);
        if (remappedIndex == invalidMeshIndex) {
            return false;
        }
        return (isDeformationType(remappedIndex, expr, DeformationType::JointsAndBlendShapes) ||
                isDeformationType(remappedIndex, expr, DeformationType::BlendShapesOnly));
    };
    markDirtyExpressionAndDependents(expressionIndex, ModifiedDataType::Sculpt, hasBlendShapes);
}

void RigImpl::setSculpt(std::uint16_t expressionIndex,
                        std::uint16_t phase,
                        std::uint16_t meshIndex,
                        ConstArrayView<fvec3> vertices) {
    status.reset();
    setSculpt(expressionIndex, phase, meshIndex, Mesh{vertices.begin(), vertices.end(), memRes});
}

void RigImpl::setSculpt(std::uint16_t expressionIndex,
                        std::uint16_t phase,
                        std::uint16_t meshIndex,
                        ConstArrayView<float> vertexXs,
                        ConstArrayView<float> vertexYs,
                        ConstArrayView<float> vertexZs) {
    status.reset();
    if ((vertexXs.size() != vertexYs.size()) || (vertexXs.size() != vertexZs.size())) {
        const auto message = formatString(memRes,
                                          "The passed-in number of vertices (%zu, %zu, %zu) is inconsistent.",
                                          vertexXs.size(),
                                          vertexYs.size(),
                                          vertexZs.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto vertexCount = static_cast<std::uint32_t>(vertexXs.size());
    Mesh mesh{vertexCount, memRes};
    for (std::uint32_t i = {}; i < vertexCount; ++i) {
        mesh[i][0] = vertexXs[i];
        mesh[i][1] = vertexYs[i];
        mesh[i][2] = vertexZs[i];
    }
    setSculpt(expressionIndex, phase, meshIndex, std::move(mesh));
}

ConstArrayView<float> RigImpl::getJointAbsolute(std::uint16_t expressionIndex,
                                                std::uint16_t phase,
                                                std::uint16_t jointIndex) const {
    status.reset();
    const auto joints = getJointsAbsolute(expressionIndex, phase);
    if (joints.size() == 0ul) {
        if (status.isOk()) {
            const auto message = formatString(memRes,
                                              "No joints found for expression `%s` (%hu).",
                                              rdfReader->getExpressionName(expressionIndex).c_str(),
                                              expressionIndex);
            status.set(InvalidArgumentError, message.c_str());
        }
        return {};
    }

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    return joints.subview(jointIndex * jointAttrCount, jointAttrCount);
}

ConstArrayView<float> RigImpl::getJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase) const {
    status.reset();

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    assert(expressionIndex < cache.expressions.size());

    const auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    auto& joints = cache.expressions[expressionIndex].phases[phase].jointAbsoluteValues;
    const auto& deltas = expression.phases[phase].joints;
    assert(expressionCalculationData.neutralJoints.size() > 0);
    const auto neutralJointsVersionToUse = expressionCalculationData.neutralJoints.size() - 1;
    // TODO: absolute values are not cached currently
    if (!deltas.empty()) {
        assert(deltas.size() == expressionCalculationData.getJointCount());
        joints.resize(deltas.size() * jointAttrCount);
        assert(neutralJointsVersionToUse < expressionCalculationData.neutralJoints.size());
        const auto& neutralJoints = expressionCalculationData.neutralJoints[neutralJointsVersionToUse].data;

        for (std::size_t i = {}; i < deltas.size(); ++i) {
            const auto& neutralTranslation = neutralJoints[i].getTranslation();
            const auto absTranslation = neutralTranslation + deltas[i].translation;

            const rad3& neutralRotation = neutralJoints[i].getRotation();
            const auto absRotation = neutralRotation + deltas[i].rotation;

            const auto& neutralScale = neutralJoints[i].getScale();
            const auto absScale = neutralScale + deltas[i].scale;

            const std::size_t base = i * jointAttrCount;

            joints[base + txOffset] = absTranslation[0];
            joints[base + tyOffset] = absTranslation[1];
            joints[base + tzOffset] = absTranslation[2];

            if (expressionCalculationData.isUnitDegree) {
                joints[base + rxOffset] = deg{absRotation[0]}.value;
                joints[base + ryOffset] = deg{absRotation[1]}.value;
                joints[base + rzOffset] = deg{absRotation[2]}.value;
            } else {
                joints[base + rxOffset] = absRotation[0].value;
                joints[base + ryOffset] = absRotation[1].value;
                joints[base + rzOffset] = absRotation[2].value;
            }

            joints[base + sxOffset] = absScale[0];
            joints[base + syOffset] = absScale[1];
            joints[base + szOffset] = absScale[2];
        }
    }

    return ConstArrayView<float>{joints};
}

ConstArrayView<float> RigImpl::getJointDelta(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t jointIndex) const {
    status.reset();
    const auto joints = getJointsDelta(expressionIndex, phase);
    if (joints.size() == 0ul) {
        if (status.isOk()) {
            const auto message = formatString(memRes,
                                              "No joints found for expression `%s` (%hu).",
                                              rdfReader->getExpressionName(expressionIndex).c_str(),
                                              expressionIndex);
            status.set(InvalidArgumentError, message.c_str());
        }
        return {};
    }

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    return joints.subview(jointIndex * jointAttrCount, jointAttrCount);
}

ConstArrayView<float> RigImpl::getJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase) const {
    status.reset();

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    assert(expressionIndex < cache.expressions.size());

    const auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    auto& joints = cache.expressions[expressionIndex].phases[phase].jointDeltaValues;
    const auto& deltas = expression.phases[phase].joints;
    // TODO: delta values are not cached currently
    if (!deltas.empty()) {
        joints.resize(deltas.size() * jointAttrCount);
        for (std::size_t i = {}; i < deltas.size(); ++i) {
            const std::size_t base = i * jointAttrCount;

            joints[base + txOffset] = deltas[i].translation[0];
            joints[base + tyOffset] = deltas[i].translation[1];
            joints[base + tzOffset] = deltas[i].translation[2];

            if (expressionCalculationData.isUnitDegree) {
                joints[base + rxOffset] = deg{deltas[i].rotation[0]}.value;
                joints[base + ryOffset] = deg{deltas[i].rotation[1]}.value;
                joints[base + rzOffset] = deg{deltas[i].rotation[2]}.value;
            } else {
                joints[base + rxOffset] = deltas[i].rotation[0].value;
                joints[base + ryOffset] = deltas[i].rotation[1].value;
                joints[base + rzOffset] = deltas[i].rotation[2].value;
            }
            joints[base + sxOffset] = deltas[i].scale[0];
            joints[base + syOffset] = deltas[i].scale[1];
            joints[base + szOffset] = deltas[i].scale[2];
        }
    }

    return ConstArrayView<float>{joints};
}

void RigImpl::setJointAbsolute(std::uint16_t expressionIndex,
                               std::uint16_t phase,
                               std::uint16_t jointIndex,
                               ConstArrayView<float> transformation) {
    status.reset();

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (!isJointAffectedByExpression(expressionIndex, jointIndex)) {
        // TODO: Should this be an error?
        return;
    }

    assert(expressionCalculationData.neutralJoints.size() > 0);
    const auto neutralJointsVersionToUse = expressionCalculationData.neutralJoints.size() - 1;
    const auto& neutralJoints = expressionCalculationData.neutralJoints[neutralJointsVersionToUse].data;

    const fvec3& neutralTranslation = neutralJoints[jointIndex].getTranslation();
    const fvec3& absoluteTranslation = {transformation[txOffset], transformation[tyOffset], transformation[tzOffset]};
    const fvec3 deltaTranslation = absoluteTranslation - neutralTranslation;

    const rad3& neutralRotation = neutralJoints[jointIndex].getRotation();

    const fvec3& absoluteRotationVec = {transformation[rxOffset], transformation[ryOffset], transformation[rzOffset]};
    rad3 absoluteRotation;
    if (expressionCalculationData.isUnitDegree) {
        absoluteRotation =
            rad3{rad{deg{absoluteRotationVec[0]}}, rad{deg{absoluteRotationVec[1]}}, rad{deg{absoluteRotationVec[2]}}};
    } else {
        absoluteRotation = rad3{rad{absoluteRotationVec[0]}, rad{absoluteRotationVec[1]}, rad{absoluteRotationVec[2]}};
    }

    const rad3 deltaRotation = absoluteRotation - neutralRotation;

    const fvec3& neutralScale = neutralJoints[jointIndex].getScale();
    const fvec3& absoluteScale = {transformation[sxOffset], transformation[syOffset], transformation[szOffset]};
    const fvec3 deltaScale = absoluteScale - neutralScale;

    expression.phases[phase].joints[jointIndex] = JointTransformationRad{deltaTranslation, deltaRotation, deltaScale};

    expressionTree->markDirtyExpressionAndDependents(expressionIndex, ModifiedDataType::Joint);
    if (isDeformationTypeOnly(expression, DeformationType::JointsOnly)) {
        expressionTree->setExpressionDirtiness(expressionIndex, ExpressionDirtiness::None);
    }
}

void RigImpl::setJoints(std::uint16_t expressionIndex, std::uint16_t phase, Vector<JointTransformationRad>&& joints) {
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(joints.size()); ++i) {
        if (!isJointAffectedByExpression(expressionIndex, i)) {
            joints[i].translation = {};
            joints[i].rotation = {};
            joints[i].scale = {};
        }
    }

    expression.phases[phase].joints = std::move(joints);

    expressionTree->markDirtyExpressionAndDependents(expressionIndex, ModifiedDataType::Joint);
    if (isDeformationTypeOnly(expression, DeformationType::JointsOnly)) {
        expressionTree->setExpressionDirtiness(expressionIndex, ExpressionDirtiness::None);
    }
}

void RigImpl::setJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) {
    status.reset();
    const std::size_t jointCount = expressionCalculationData.getJointCount();
    if (transformations.size() != (jointCount * jointAttrCount)) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of joints (%zu) does not match the expected number of joints (%zu).",
                         transformations.size() / jointAttrCount,
                         jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Vector<JointTransformationRad> joints{memRes};
    joints.reserve(jointCount);

    assert(expressionCalculationData.neutralJoints.size() > 0);
    const auto neutralJointsVersionToUse = expressionCalculationData.neutralJoints.size() - 1;
    const auto& neutralJoints = expressionCalculationData.neutralJoints[neutralJointsVersionToUse].data;

    for (std::size_t i = {}; i < jointCount; ++i) {
        const auto absolute = transformations.subview(i * jointAttrCount, jointAttrCount);
        const fvec3& neutralTranslation = neutralJoints[i].getTranslation();
        const fvec3 deltaTranslation = fvec3{absolute[txOffset], absolute[tyOffset], absolute[tzOffset]} - neutralTranslation;

        const rad3& neutralRotation = neutralJoints[i].getRotation();
        rad3 deltaRotation;
        if (expressionCalculationData.isUnitDegree) {
            deltaRotation =
                rad3{rad{deg{absolute[rxOffset]}}, rad{deg{absolute[ryOffset]}}, rad{deg{absolute[rzOffset]}}} - neutralRotation;
        } else {
            deltaRotation = rad3{rad{absolute[rxOffset]}, rad{absolute[ryOffset]}, rad{absolute[rzOffset]}} - neutralRotation;
        }

        const fvec3& neutralScale = neutralJoints[i].getScale();
        const fvec3 deltaScale = fvec3{absolute[sxOffset], absolute[syOffset], absolute[szOffset]} - neutralScale;
        joints.emplace_back(deltaTranslation, deltaRotation, deltaScale);
    }
    setJoints(expressionIndex, phase, std::move(joints));
}

void RigImpl::setJointsAbsolute(std::uint16_t expressionIndex,
                                std::uint16_t phase,
                                ConstArrayView<float> translationXs,
                                ConstArrayView<float> translationYs,
                                ConstArrayView<float> translationZs,
                                ConstArrayView<float> rotationXs,
                                ConstArrayView<float> rotationYs,
                                ConstArrayView<float> rotationZs,
                                ConstArrayView<float> scaleXs,
                                ConstArrayView<float> scaleYs,
                                ConstArrayView<float> scaleZs) {
    status.reset();
    const std::size_t jointCount = expressionCalculationData.getJointCount();
    if ((translationXs.size() != jointCount) || (translationYs.size() != jointCount) || (translationZs.size() != jointCount) ||
        (rotationXs.size() != jointCount) || (rotationYs.size() != jointCount) || (rotationZs.size() != jointCount) ||
        (scaleXs.size() != jointCount) || (scaleYs.size() != jointCount) || (scaleZs.size() != jointCount)) {
        const auto message = formatString(memRes,
                                          "The passed-in number of joints (%zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu) "
                                          "does not match the expected number of joints (%zu).",
                                          translationXs.size(),
                                          translationYs.size(),
                                          translationZs.size(),
                                          rotationXs.size(),
                                          rotationYs.size(),
                                          rotationZs.size(),
                                          scaleXs.size(),
                                          scaleYs.size(),
                                          scaleZs.size(),
                                          jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Vector<JointTransformationRad> joints{memRes};
    joints.reserve(jointCount);

    assert(expressionCalculationData.neutralJoints.size() > 0);
    const auto neutralJointsVersionToUse = expressionCalculationData.neutralJoints.size() - 1;
    const auto& neutralJoints = expressionCalculationData.neutralJoints[neutralJointsVersionToUse].data;

    for (std::size_t i = {}; i < jointCount; ++i) {
        const fvec3& neutralTranslation = neutralJoints[i].getTranslation();
        const fvec3 deltaTranslation = fvec3{translationXs[i], translationYs[i], translationZs[i]} - neutralTranslation;

        const rad3& neutralRotation = neutralJoints[i].getRotation();

        rad3 deltaRotation;
        if (expressionCalculationData.isUnitDegree) {
            deltaRotation = rad3{rad{deg{rotationXs[i]}}, rad{deg{rotationYs[i]}}, rad{deg{rotationZs[i]}}} - neutralRotation;
        } else {
            deltaRotation = rad3{rad{rotationXs[i]}, rad{rotationYs[i]}, rad{rotationZs[i]}} - neutralRotation;
        }

        const fvec3& neutralScale = neutralJoints[i].getScale();
        const fvec3 deltaScale = fvec3{scaleXs[i], scaleYs[i], scaleZs[i]} - neutralScale;
        joints.emplace_back(deltaTranslation, deltaRotation, deltaScale);
    }
    setJoints(expressionIndex, phase, std::move(joints));
}

void RigImpl::setJointDelta(std::uint16_t expressionIndex,
                            std::uint16_t phase,
                            std::uint16_t jointIndex,
                            ConstArrayView<float> transformation) {
    status.reset();

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (!isJointAffectedByExpression(expressionIndex, jointIndex)) {
        // TODO: Should this be an error?
        return;
    }
    const fvec3 deltaTranslation = {transformation[txOffset], transformation[tyOffset], transformation[tzOffset]};
    const fvec3 deltaRotation = {transformation[rxOffset], transformation[ryOffset], transformation[rzOffset]};
    const fvec3 deltaScale = {transformation[sxOffset], transformation[syOffset], transformation[szOffset]};

    rad3 deltaRotationRadians;
    if (expressionCalculationData.isUnitDegree) {
        deltaRotationRadians = rad3{rad{deg{deltaRotation[0]}}, rad{deg{deltaRotation[1]}}, rad{deg{deltaRotation[2]}}};
    } else {
        deltaRotationRadians = rad3{rad{deltaRotation[0]}, rad{deltaRotation[1]}, rad{deltaRotation[2]}};
    }

    expression.phases[phase].joints[jointIndex] = JointTransformationRad{deltaTranslation, deltaRotationRadians, deltaScale};

    expressionTree->markDirtyExpressionAndDependents(expressionIndex, ModifiedDataType::Joint);
    if (isDeformationTypeOnly(expression, DeformationType::JointsOnly)) {
        expressionTree->setExpressionDirtiness(expressionIndex, ExpressionDirtiness::None);
    }
}

void RigImpl::setJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) {
    status.reset();
    const std::size_t jointCount = expressionCalculationData.getJointCount();
    if (transformations.size() != (jointCount * jointAttrCount)) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of joints (%zu) does not match the expected number of joints (%zu).",
                         transformations.size() / jointAttrCount,
                         jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Vector<JointTransformationRad> joints{memRes};
    joints.reserve(jointCount);

    for (std::size_t i = {}; i < jointCount; ++i) {
        const auto deltas = transformations.subview(i * jointAttrCount, jointAttrCount);
        const fvec3 deltaTranslation = fvec3{deltas[txOffset], deltas[tyOffset], deltas[tzOffset]};
        const fvec3 deltaRotation = fvec3{deltas[rxOffset], deltas[ryOffset], deltas[rzOffset]};
        auto angle2rad = [this](float angle) { return expressionCalculationData.isUnitDegree ? rad{deg{angle}} : rad{angle}; };
        const rad3 deltaRotationRadians =
            rad3{angle2rad(deltaRotation[0]), angle2rad(deltaRotation[1]), angle2rad(deltaRotation[2])};
        const fvec3 deltaScale = fvec3{deltas[sxOffset], deltas[syOffset], deltas[szOffset]};
        joints.emplace_back(deltaTranslation, deltaRotationRadians, deltaScale);
    }
    setJoints(expressionIndex, phase, std::move(joints));
}

void RigImpl::setJointsDelta(std::uint16_t expressionIndex,
                             std::uint16_t phase,
                             ConstArrayView<float> translationXs,
                             ConstArrayView<float> translationYs,
                             ConstArrayView<float> translationZs,
                             ConstArrayView<float> rotationXs,
                             ConstArrayView<float> rotationYs,
                             ConstArrayView<float> rotationZs,
                             ConstArrayView<float> scaleXs,
                             ConstArrayView<float> scaleYs,
                             ConstArrayView<float> scaleZs) {
    status.reset();
    const std::size_t jointCount = expressionCalculationData.getJointCount();
    if ((translationXs.size() != jointCount) || (translationYs.size() != jointCount) || (translationZs.size() != jointCount) ||
        (rotationXs.size() != jointCount) || (rotationYs.size() != jointCount) || (rotationZs.size() != jointCount) ||
        (scaleXs.size() != jointCount) || (scaleYs.size() != jointCount) || (scaleZs.size() != jointCount)) {
        const auto message = formatString(memRes,
                                          "The passed-in number of joints (%zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu) "
                                          "does not match the expected number of joints (%zu).",
                                          translationXs.size(),
                                          translationYs.size(),
                                          translationZs.size(),
                                          rotationXs.size(),
                                          rotationYs.size(),
                                          rotationZs.size(),
                                          scaleXs.size(),
                                          scaleYs.size(),
                                          scaleZs.size(),
                                          jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Vector<JointTransformationRad> joints{memRes};
    joints.reserve(jointCount);

    for (std::size_t i = {}; i < jointCount; ++i) {
        const fvec3 deltaTranslation = fvec3{translationXs[i], translationYs[i], translationZs[i]};
        const fvec3 deltaRotation = fvec3{rotationXs[i], rotationYs[i], rotationZs[i]};
        rad3 deltaRotationRadians;
        if (expressionCalculationData.isUnitDegree) {
            deltaRotationRadians = rad3{rad{deg{deltaRotation[0]}}, rad{deg{deltaRotation[1]}}, rad{deg{deltaRotation[2]}}};
        } else {
            deltaRotationRadians = rad3{rad{deltaRotation[0]}, rad{deltaRotation[1]}, rad{deltaRotation[2]}};
        }
        const fvec3 deltaScale = fvec3{scaleXs[i], scaleYs[i], scaleZs[i]};
        joints.emplace_back(deltaTranslation, deltaRotationRadians, deltaScale);
    }
    setJoints(expressionIndex, phase, std::move(joints));
}

ConstArrayView<std::uint32_t> RigImpl::getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                            std::uint16_t phase,
                                                                            std::uint16_t meshIndex) const {
    status.reset();
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto remappedMeshIndex = findRemappedMeshIndex(expression, meshIndex);
    if (remappedMeshIndex == invalidMeshIndex) {
        return {};
    }

    if (expression.deformationTypes[remappedMeshIndex] == DeformationType::JointsOnly) {
        return {};
    }

    return expression.phases[phase].correctiveBlendShapes[remappedMeshIndex].getVertexIndices();
}

ConstArrayView<fvec3> RigImpl::getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                             std::uint16_t phase,
                                                             std::uint16_t meshIndex) const {
    status.reset();
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto remappedMeshIndex = findRemappedMeshIndex(expression, meshIndex);
    if (remappedMeshIndex == invalidMeshIndex) {
        return {};
    }

    if (expression.deformationTypes[remappedMeshIndex] == DeformationType::JointsOnly) {
        return {};
    }

    return expression.phases[phase].correctiveBlendShapes[remappedMeshIndex].getDeltas();
}

void RigImpl::setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                      std::uint16_t phase,
                                      std::uint16_t meshIndex,
                                      CorrectiveBlendShape&& cbs) {
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    auto& expression = rawExpressions[expressionIndex];
    if (phase >= expression.phases.size()) {
        const auto message = formatString(memRes,
                                          "Phase %hu not supported by expression `%s` (%hu) (containing %zu phases).",
                                          phase,
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          expression.phases.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto remappedMeshIndex = findRemappedMeshIndex(expression, meshIndex);
    if (remappedMeshIndex == invalidMeshIndex) {
        return;
    }

    if (expression.deformationTypes[remappedMeshIndex] == DeformationType::JointsOnly) {
        const auto message = formatString(memRes,
                                          "Expression `%s` (%hu) is joints-only for mesh `%s` (%hu).",
                                          rdfReader->getExpressionName(expressionIndex).c_str(),
                                          expressionIndex,
                                          dnaReader->getMeshName(meshIndex).c_str(),
                                          meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    expression.phases[phase].correctiveBlendShapes[remappedMeshIndex] = std::move(cbs);
    const auto hasBlendShapes = [this, meshIndex](const RawExpression& expr) {
        const auto remappedIndex = findRemappedMeshIndex(expr, meshIndex);
        if (remappedIndex == invalidMeshIndex) {
            return false;
        }
        return (isDeformationType(remappedIndex, expr, DeformationType::JointsAndBlendShapes) ||
                isDeformationType(remappedIndex, expr, DeformationType::BlendShapesOnly));
    };
    markDirtyExpressionAndDependents(expressionIndex, ModifiedDataType::CorrectiveBlendShape, hasBlendShapes);
}

void RigImpl::setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                      std::uint16_t phase,
                                      std::uint16_t meshIndex,
                                      ConstArrayView<std::uint32_t> vertexIndices,
                                      ConstArrayView<fvec3> deltas) {
    status.reset();

    const auto deltaCount = vertexIndices.size();
    if (vertexIndices.size() != deltas.size()) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of vertex indices (%zu) does not match the passed-in number of deltas (%zu).",
                         vertexIndices.size(),
                         deltas.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto meshVertexCount = getVertexCount(meshIndex);
    if (deltaCount > meshVertexCount) {
        const auto message = formatString(
            memRes,
            "The passed-in number of vertex indices (%zu) is greater than the number of vertices in neutral mesh (%lu).",
            deltaCount,
            meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    CorrectiveBlendShape cbs{vertexIndices, deltas, meshVertexCount, memRes};
    setCorrectiveBlendShape(expressionIndex, phase, meshIndex, std::move(cbs));
}

void RigImpl::setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                      std::uint16_t phase,
                                      std::uint16_t meshIndex,
                                      ConstArrayView<std::uint32_t> vertexIndices,
                                      ConstArrayView<float> deltaXs,
                                      ConstArrayView<float> deltaYs,
                                      ConstArrayView<float> deltaZs) {
    status.reset();

    const auto deltaCount = vertexIndices.size();
    if ((deltaXs.size() != deltaCount) || (deltaYs.size() != deltaCount) || (deltaZs.size() != deltaCount)) {
        const auto message = formatString(
            memRes,
            "The passed-in number of vertex indices (%zu) does not match the passed-in number of deltas (%zu, %zu, %zu).",
            vertexIndices.size(),
            deltaXs.size(),
            deltaYs.size(),
            deltaZs.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto meshVertexCount = getVertexCount(meshIndex);
    if (deltaCount > meshVertexCount) {
        const auto message = formatString(
            memRes,
            "The passed-in number of vertex indices (%zu) is greater than the number of vertices in neutral mesh (%lu).",
            deltaCount,
            meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    CorrectiveBlendShape cbs{vertexIndices, deltaXs, deltaYs, deltaZs, meshVertexCount, memRes};
    setCorrectiveBlendShape(expressionIndex, phase, meshIndex, std::move(cbs));
}

ConstArrayView<fvec3> RigImpl::getNeutralMesh(std::uint16_t meshIndex) const {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
    assert(meshIndex < neutralMeshes.size());
    const Mesh& neutralMesh = neutralMeshes[meshIndex];
    return ConstArrayView<fvec3>{neutralMesh.data(), neutralMesh.getVertexCount()};
}

void RigImpl::setNeutralMesh(std::uint16_t meshIndex, Mesh&& neutralMesh) {
    // If no expressions have been calculated with this version, we can change it as we please. Otherwise, we create a new
    // version of neutral meshes by copying all meshes from previous version, and then change the one that is set through
    // this method.
    if (expressionCalculationData.neutralMeshes.back().expressionCount != 0) {
        const auto currentSize = static_cast<std::uint16_t>(expressionCalculationData.neutralMeshes.size());
        const auto& latestNeutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        expressionCalculationData.neutralMeshes.push_back({currentSize, 0, latestNeutralMeshes});
    }

    auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
    assert(meshIndex < neutralMeshes.size());
    neutralMeshes[meshIndex] = std::move(neutralMesh);
    const auto hasBlendShapes = [this, meshIndex](const RawExpression& expr) {
        const auto remappedMeshIndex = findRemappedMeshIndex(expr, meshIndex);
        if (remappedMeshIndex == invalidMeshIndex) {
            return false;
        }
        return (isDeformationType(remappedMeshIndex, expr, DeformationType::JointsAndBlendShapes) ||
                isDeformationType(remappedMeshIndex, expr, DeformationType::BlendShapesOnly));
    };
    markDirtyAll(hasBlendShapes);
}

void RigImpl::setNeutralMesh(std::uint16_t meshIndex, ConstArrayView<fvec3> vertices) {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const std::size_t vertexCount = getVertexCount(meshIndex);
    if (vertices.size() != vertexCount) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of vertices (%zu) does not match the expected number of vertices (%zu).",
                         vertices.size(),
                         vertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Mesh neutralMesh{vertices.begin(), vertices.end(), memRes};
    setNeutralMesh(meshIndex, std::move(neutralMesh));
}

void RigImpl::setNeutralMesh(std::uint16_t meshIndex,
                             ConstArrayView<float> vertexXs,
                             ConstArrayView<float> vertexYs,
                             ConstArrayView<float> vertexZs) {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if ((vertexXs.size() != vertexYs.size()) || (vertexXs.size() != vertexZs.size())) {
        const auto message = formatString(memRes,
                                          "The passed-in number of vertices (%zu, %zu, %zu) is inconsistent.",
                                          vertexXs.size(),
                                          vertexYs.size(),
                                          vertexZs.size());
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const std::size_t vertexCount = getVertexCount(meshIndex);
    if (vertexXs.size() != vertexCount) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of vertices (%zu) does not match the expected number of vertices (%zu).",
                         vertexXs.size(),
                         vertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    Mesh neutralMesh{static_cast<std::uint32_t>(vertexCount), memRes};
    for (std::uint32_t i = {}; i < vertexCount; ++i) {
        neutralMesh[i][0] = vertexXs[i];
        neutralMesh[i][1] = vertexYs[i];
        neutralMesh[i][2] = vertexZs[i];
    }
    setNeutralMesh(meshIndex, std::move(neutralMesh));
}

ConstArrayView<float> RigImpl::getNeutralJoint(std::uint16_t jointIndex) const {
    status.reset();
    const auto neutralJoints = getNeutralJoints();
    if (neutralJoints.size() == 0ul) {
        return {};
    }

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    return neutralJoints.subview(jointIndex * jointAttrCount, jointAttrCount);
}

ConstArrayView<float> RigImpl::getNeutralJoints() const {
    status.reset();
    // TODO: neutral values are recomputed every time now (implement some sort of caching / invalidation)
    cache.neutralJointValues.resize(expressionCalculationData.getJointCount() * jointAttrCount);

    const auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;

    for (std::size_t i = {}; i < expressionCalculationData.getJointCount(); ++i) {
        const fvec3& neutralTranslation = neutralJoints[i].getTranslation();
        const rad3& neutralRotation = neutralJoints[i].getOrient();
        const fvec3& neutralScale = neutralJoints[i].getScale();

        const std::size_t base = i * jointAttrCount;

        cache.neutralJointValues[base + txOffset] = neutralTranslation[0];
        cache.neutralJointValues[base + tyOffset] = neutralTranslation[1];
        cache.neutralJointValues[base + tzOffset] = neutralTranslation[2];

        if (expressionCalculationData.isUnitDegree) {
            cache.neutralJointValues[base + rxOffset] = deg{neutralRotation[0]}.value;
            cache.neutralJointValues[base + ryOffset] = deg{neutralRotation[1]}.value;
            cache.neutralJointValues[base + rzOffset] = deg{neutralRotation[2]}.value;
        } else {
            cache.neutralJointValues[base + rxOffset] = neutralRotation[0].value;
            cache.neutralJointValues[base + ryOffset] = neutralRotation[1].value;
            cache.neutralJointValues[base + rzOffset] = neutralRotation[2].value;
        }

        cache.neutralJointValues[base + sxOffset] = neutralScale[0];
        cache.neutralJointValues[base + syOffset] = neutralScale[1];
        cache.neutralJointValues[base + szOffset] = neutralScale[2];
    }

    return ConstArrayView<float>{cache.neutralJointValues};
}

void RigImpl::setNeutralJointValues(std::uint16_t jointIndex, ConstArrayView<float> transformation) {
    const fvec3& neutralTranslation = {transformation[txOffset], transformation[tyOffset], transformation[tzOffset]};
    const fvec3& neutralRotationVec = {transformation[rxOffset], transformation[ryOffset], transformation[rzOffset]};
    rad3 neutralRotation;
    if (expressionCalculationData.isUnitDegree) {
        neutralRotation = rad3{rad{deg{neutralRotationVec[0]}}, rad{deg{neutralRotationVec[1]}}, rad{deg{neutralRotationVec[2]}}};
    } else {
        neutralRotation = rad3{rad{neutralRotationVec[0]}, rad{neutralRotationVec[1]}, rad{neutralRotationVec[2]}};
    }

    const fvec3& neutralScale = {transformation[sxOffset], transformation[syOffset], transformation[szOffset]};

    // If no expressions have been calculated with this version, we can change it as we please. Otherwise, we create a new
    // version of neutral joints by copying all joints from previous version, and then change the one that is set through
    // this method.
    if (expressionCalculationData.neutralJoints.back().expressionCount != 0) {
        const auto currentSize = static_cast<std::uint16_t>(expressionCalculationData.neutralJoints.size());
        const auto& newNeutralJoints =
            Vector<Joint>{expressionCalculationData.getJointCount(),
                          Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, memRes},
                          memRes};
        expressionCalculationData.neutralJoints.push_back({currentSize, 0, newNeutralJoints});
        auto& jointHierarchy = expressionCalculationData.neutralJoints.back().data;
        JointHierarchy::clone(expressionCalculationData.neutralJoints[currentSize - 1u].data,
                              {jointHierarchy.data(), jointHierarchy.size()},
                              memRes);
    }

    auto& neutralJoint = expressionCalculationData.neutralJoints.back().data[jointIndex];
    neutralJoint.setTranslation(neutralTranslation);
    neutralJoint.setOrient(neutralRotation);
    neutralJoint.setScale(neutralScale);
}

void RigImpl::setNeutralJoint(std::uint16_t jointIndex, ConstArrayView<float> transformation) {
    status.reset();

    if (jointIndex >= expressionCalculationData.getJointCount()) {
        const auto message = formatString(memRes, "Joint index `%hu` is out of bounds.", jointIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    assert(jointIndex < expressionCalculationData.getJointCount());

    setNeutralJointValues(jointIndex, transformation);
    const auto hasJointsAndBlendShapes = [](const RawExpression& expr) {
        return isDeformationType(expr, DeformationType::JointsAndBlendShapes);
    };
    markDirtyAll(hasJointsAndBlendShapes);
}

void RigImpl::setNeutralJoints(ConstArrayView<float> transformations) {
    status.reset();
    const auto jointCount = expressionCalculationData.getJointCount();
    if (transformations.size() != (jointCount * jointAttrCount)) {
        const auto message =
            formatString(memRes,
                         "The passed-in number of joints (%zu) does not match the expected number of joints (%zu).",
                         transformations.size() / jointAttrCount,
                         jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    for (std::uint16_t i = {}; i < jointCount; ++i) {
        setNeutralJointValues(i, transformations.subview(i * jointAttrCount, jointAttrCount));
    }

    const auto hasJointsAndBlendShapes = [](const RawExpression& expr) {
        return isDeformationType(expr, DeformationType::JointsAndBlendShapes);
    };
    markDirtyAll(hasJointsAndBlendShapes);
}

void RigImpl::setNeutralJoints(ConstArrayView<float> translationXs,
                               ConstArrayView<float> translationYs,
                               ConstArrayView<float> translationZs,
                               ConstArrayView<float> rotationXs,
                               ConstArrayView<float> rotationYs,
                               ConstArrayView<float> rotationZs,
                               ConstArrayView<float> scaleXs,
                               ConstArrayView<float> scaleYs,
                               ConstArrayView<float> scaleZs) {
    status.reset();
    const auto jointCount = expressionCalculationData.getJointCount();
    if ((translationXs.size() != jointCount) || (translationYs.size() != jointCount) || (translationZs.size() != jointCount) ||
        (rotationXs.size() != jointCount) || (rotationYs.size() != jointCount) || (rotationZs.size() != jointCount) ||
        (scaleXs.size() != jointCount) || (scaleYs.size() != jointCount) || (scaleZs.size() != jointCount)) {
        const auto message = formatString(memRes,
                                          "The passed-in number of joints (%zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu, %zu) "
                                          "does not match the expected number of joints (%zu).",
                                          translationXs.size(),
                                          translationYs.size(),
                                          translationZs.size(),
                                          rotationXs.size(),
                                          rotationYs.size(),
                                          rotationZs.size(),
                                          scaleXs.size(),
                                          scaleYs.size(),
                                          scaleZs.size(),
                                          jointCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    for (std::uint16_t i = {}; i < jointCount; ++i) {
        const float transformation[] = {translationXs[i],
                                        translationYs[i],
                                        translationZs[i],
                                        rotationXs[i],
                                        rotationYs[i],
                                        rotationZs[i],
                                        scaleXs[i],
                                        scaleYs[i],
                                        scaleZs[i]};
        setNeutralJointValues(i, ConstArrayView<float>{transformation, jointAttrCount});
    }
    const auto hasJointsAndBlendShapes = [](const RawExpression& expr) {
        return isDeformationType(expr, DeformationType::JointsAndBlendShapes);
    };
    markDirtyAll(hasJointsAndBlendShapes);
}

void RigImpl::setSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex, ConstArrayView<float> values) {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }
    const auto meshVertexCount = getVertexCount(meshIndex);
    if (vertexIndex >= meshVertexCount) {
        const auto message = formatString(memRes,
                                          "The passed-in vertexIndex (%u) is out of bounds. Mesh `%s` (%hu) has %u vertices.",
                                          vertexIndex,
                                          dnaReader->getMeshName(meshIndex).c_str(),
                                          meshIndex,
                                          meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    const auto nonZeroWeightValueCount = values.size() - static_cast<std::size_t>(std::count(values.begin(), values.end(), 0.0f));
    if (nonZeroWeightValueCount > dnaReader->getMaximumInfluencePerVertex(meshIndex)) {
        const auto message = formatString(
            memRes,
            "The passed-in non-zero skin weight value count (%u) surpasses maximum allowed influence per vertex (%hu).",
            nonZeroWeightValueCount,
            dnaReader->getMaximumInfluencePerVertex(meshIndex));
        status.set(MaximumInfluencePerVertexError, message.c_str());
        return;
    }
    auto negativeValueIt =
        std::find_if(values.begin(), values.end(), [](float value) { return (value < 0.0f) && (std::fabs(value) > 1e-5f); });
    if (negativeValueIt != values.end()) {
        const auto message =
            formatString(memRes, "The passed-in skin weight values contain negative value (%f).", *negativeValueIt);
        status.set(NegativeSkinWeightValuesError, message.c_str());
        return;
    }
    if (expressionCalculationData.skinWeights.back().expressionCount != 0) {
        const auto currentSize = static_cast<std::uint16_t>(expressionCalculationData.skinWeights.size());
        const auto& latestSkinWeights = expressionCalculationData.skinWeights.back().data;
        expressionCalculationData.skinWeights.push_back({currentSize, 0, latestSkinWeights});
    }

    auto& skinWeights = expressionCalculationData.skinWeights.back().data;

    assert(skinWeights.size() == expressionCalculationData.getMeshCount());
    assert(skinWeights[meshIndex].size() == meshVertexCount);
    skinWeights[meshIndex][vertexIndex].resize(values.size());
    for (std::size_t i = 0u; i < values.size(); i++) {
        skinWeights[meshIndex][vertexIndex][i].weight = values[i];
    }
    const auto hasJointsAndBlendShapes = [this, meshIndex](const RawExpression& expr) {
        const auto remappedMeshIndex = findRemappedMeshIndex(expr, meshIndex);
        if (remappedMeshIndex == invalidMeshIndex) {
            return false;
        }
        return isDeformationType(remappedMeshIndex, expr, DeformationType::JointsAndBlendShapes);
    };
    markDirtyAll(hasJointsAndBlendShapes);
}

void RigImpl::setSkinWeightJointIndices(std::uint16_t meshIndex,
                                        std::uint32_t vertexIndex,
                                        ConstArrayView<std::uint16_t> jointIndices) {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }
    const auto meshVertexCount = getVertexCount(meshIndex);
    if (vertexIndex >= meshVertexCount) {
        const auto message = formatString(memRes,
                                          "The passed-in vertexIndex (%u) is out of bounds. Mesh `%s` (%hu) has %u vertices.",
                                          vertexIndex,
                                          dnaReader->getMeshName(meshIndex).c_str(),
                                          meshIndex,
                                          meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }
    if (expressionCalculationData.skinWeights.back().expressionCount != 0) {
        const auto currentSize = static_cast<std::uint16_t>(expressionCalculationData.skinWeights.size());
        const auto& latestSkinWeights = expressionCalculationData.skinWeights.back().data;
        expressionCalculationData.skinWeights.push_back({currentSize, 0, latestSkinWeights});
    }

    auto& skinWeights = expressionCalculationData.skinWeights.back().data;
    assert(skinWeights.size() == expressionCalculationData.getMeshCount());
    assert(skinWeights[meshIndex].size() == meshVertexCount);
    skinWeights[meshIndex][vertexIndex].resize(jointIndices.size());
    for (std::size_t i = 0u; i < jointIndices.size(); i++) {
        skinWeights[meshIndex][vertexIndex][i].jointIndex = jointIndices[i];
    }
    const auto hasJointsAndBlendShapes = [this, meshIndex](const RawExpression& expr) {
        const auto remappedMeshIndex = findRemappedMeshIndex(expr, meshIndex);
        if (remappedMeshIndex == invalidMeshIndex) {
            return false;
        }
        return isDeformationType(remappedMeshIndex, expr, DeformationType::JointsAndBlendShapes);
    };
    markDirtyAll(hasJointsAndBlendShapes);
}

ConstArrayView<float> RigImpl::getSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }
    const auto meshVertexCount = getVertexCount(meshIndex);
    if (vertexIndex >= meshVertexCount) {
        const auto message = formatString(memRes,
                                          "The passed-in vertexIndex (%u) is out of bounds. Mesh `%s` (%hu) has %u vertices.",
                                          vertexIndex,
                                          dnaReader->getMeshName(meshIndex).c_str(),
                                          meshIndex,
                                          meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }
    const auto& skinWeights = expressionCalculationData.skinWeights.back().data;
    if (meshIndex >= skinWeights.size()) {
        return {};
    }
    cache.skinWeightValues.resize(expressionCalculationData.getMeshCount());
    if (vertexIndex >= skinWeights[meshIndex].size()) {
        return {};
    }
    cache.skinWeightValues[meshIndex].resize(meshVertexCount);
    const auto& src = skinWeights[meshIndex][vertexIndex];
    cache.skinWeightValues[meshIndex][vertexIndex].resize(src.size());
    for (std::size_t i = 0; i < src.size(); i++) {
        cache.skinWeightValues[meshIndex][vertexIndex][i] = src[i].weight;
    }
    return ConstArrayView<float>{cache.skinWeightValues[meshIndex][vertexIndex]};
}

ConstArrayView<std::uint16_t> RigImpl::getSkinWeightJointIndices(std::uint16_t meshIndex, std::uint32_t vertexIndex) const {
    status.reset();
    if (meshIndex >= expressionCalculationData.getMeshCount()) {
        const auto message = formatString(memRes, "Mesh index `%hu` is out of bounds.", meshIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }
    const auto meshVertexCount = getVertexCount(meshIndex);
    if (vertexIndex >= meshVertexCount) {
        const auto message = formatString(memRes,
                                          "The passed-in vertexIndex (%u) is out of bounds. Mesh `%s` (%hu) has %u vertices.",
                                          vertexIndex,
                                          dnaReader->getMeshName(meshIndex).c_str(),
                                          meshIndex,
                                          meshVertexCount);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }

    const auto& skinWeights = expressionCalculationData.skinWeights.back().data;
    if (meshIndex >= skinWeights.size()) {
        return {};
    }
    cache.skinWeightJointIndices.resize(expressionCalculationData.getMeshCount());
    if (vertexIndex >= skinWeights[meshIndex].size()) {
        return {};
    }
    cache.skinWeightJointIndices[meshIndex].resize(meshVertexCount);
    const auto& src = skinWeights[meshIndex][vertexIndex];
    cache.skinWeightJointIndices[meshIndex][vertexIndex].resize(src.size());
    for (std::size_t i = 0; i < src.size(); i++) {
        cache.skinWeightJointIndices[meshIndex][vertexIndex][i] = src[i].jointIndex;
    }
    return ConstArrayView<std::uint16_t>{cache.skinWeightJointIndices[meshIndex][vertexIndex]};
}

void RigImpl::calculateExpression(std::uint16_t expressionIndex) {
    status.reset();

    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }
    // TODO: Should we add filter as a parameter to this method? Do we remove this method?
    expressionTree->evaluateExpression(expressionCalculationData,
                                       ArrayView<RawExpression>{rawExpressions},
                                       expressionIndex,
                                       rdfReader);
}

std::uint16_t RigImpl::getExpressionCount() const {
    return rdfReader->getExpressionCount();
}

void RigImpl::calculateExpressions(const ExpressionCalculationFilter& filterParams) {
    if (filterParams.getExpressionCalculationType() == ExpressionCalculationType::Sculpt) {
        const auto filter = ExpressionTree::getFilter(filterParams);
        ArrayView<RawExpression> rawExpressionsView{rawExpressions};
        for (std::uint16_t expressionIndex = {}; expressionIndex < static_cast<std::uint16_t>(rawExpressionsView.size());
             ++expressionIndex) {
            if (filter(expressionTree.get(), expressionCalculationData, rawExpressionsView, expressionIndex)) {
                for (std::size_t phaseIdx = 0u; phaseIdx < rawExpressionsView[expressionIndex].phases.size(); ++phaseIdx) {
                    for (std::size_t i = 0u; i < rawExpressionsView[expressionIndex].meshIndices.size(); i++) {
                        calculateSculpt(rawExpressionsView[expressionIndex],
                                        static_cast<std::uint16_t>(phaseIdx),
                                        static_cast<std::uint16_t>(i),
                                        expressionCalculationData,
                                        VersionForCalculation::Latest,
                                        VersionForCalculation::Latest,
                                        memRes);
                    }
                }
                auto dirtiness = expressionTree->getExpressionDirtiness(expressionIndex);
                // Mark sculpts as clean
                dirtiness &= ~ExpressionDirtiness::Sculpt;
                expressionTree->setExpressionDirtiness(expressionIndex, dirtiness);
            }
        }
    } else {
        expressionTree->evaluateForward(expressionCalculationData,
                                        ArrayView<RawExpression>{rawExpressions},
                                        rdfReader,
                                        ExpressionTree::getFilter(filterParams));
    }
}

void RigImpl::calculateExpressions() {
    calculateExpressions(ExpressionCalculationFilter{memRes});
}

ConstArrayView<std::uint16_t> RigImpl::getDependentExpressionIndices(std::uint16_t expressionIndex) const {
    status.reset();
    if (expressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Expression index `%hu` is out of bounds.", expressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return {};
    }
    assert(expressionIndex < cache.expressions.size());
    auto& dependentExpressions = cache.expressions[expressionIndex].dependentExpressions;
    if (dependentExpressions.empty()) {
        auto dependentSet = expressionTree->getAllDependents(expressionIndex);
        dependentExpressions = {dependentSet.begin(), dependentSet.end(), memRes};
    }
    return ConstArrayView<std::uint16_t>{dependentExpressions};
}

ConstArrayView<std::uint16_t> RigImpl::getDirtyExpressionIndices() const {
    return expressionTree->getDirtyExpressions();
}

ConstArrayView<ExpressionDirtiness> RigImpl::getDirtyExpressionFlags() const {
    return expressionTree->getDirtyExpressionFlags();
}

void RigImpl::setDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) {
    for (auto index : expressionIndices) {
        expressionTree->setExpressionDirtiness(index,
                                               ExpressionDirtiness::Joint | ExpressionDirtiness::CorrectiveBlendShape |
                                                   ExpressionDirtiness::Sculpt);
    }
}

void RigImpl::clearDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) {
    for (auto index : expressionIndices) {
        expressionTree->setExpressionDirtiness(index, ExpressionDirtiness::None);
    }
}

void RigImpl::calculateDelta(const Rig& previous, RigDelta& delta) const {
    status.reset();
    // TODO: can we check that previous and this Rig have the same expressions?
    assert(getExpressionCount() == previous.getExpressionCount());
    for (auto exprIdx : delta.getExpressionIndices()) {
        if (exprIdx >= rawExpressions.size()) {
            const auto message =
                formatString(memRes,
                             "Expression index out of bounds. Expression (%u) does not exist in Rig (expression count: %u).",
                             exprIdx,
                             rawExpressions.size());
            status.set(Rig::ExpressionIndexOutOfBounds, message.c_str());
            return;
        }
        const auto& expression = rawExpressions[exprIdx];
        for (std::uint16_t phase = {}; phase < static_cast<std::uint16_t>(expression.phases.size()); ++phase) {
            // calculate and set joint delta
            const auto absoluteJoints = getJointsAbsolute(exprIdx, phase);
            const auto neutralJoints = getNeutralJoints();
            const auto jointCount = absoluteJoints.size() / jointAttrCount;
            assert(neutralJoints.size() == absoluteJoints.size());
            Vector<float> joints{jointCount * jointAttrCount, {}, memRes};
            for (std::size_t j = 0; j < joints.size(); ++j) {
                joints[j] = absoluteJoints[j] - neutralJoints[j];
            }

            const auto prevAbsoluteJoints = previous.getJointsAbsolute(exprIdx, phase);
            const auto prevNeutralJoints = previous.getNeutralJoints();
            assert(prevAbsoluteJoints.size() == absoluteJoints.size());
            assert(prevNeutralJoints.size() == absoluteJoints.size());
            Vector<float> prevJoints{jointCount * jointAttrCount, {}, memRes};
            for (std::size_t j = 0; j < prevJoints.size(); ++j) {
                prevJoints[j] = prevAbsoluteJoints[j] - prevNeutralJoints[j];
            }
            assert(joints.size() == prevJoints.size());
            // TODO: should we use memRes from delta Rig?
            Vector<float> jointDeltas{jointCount * jointAttrCount, {}, memRes};
            for (std::size_t j = 0; j < jointDeltas.size(); ++j) {
                jointDeltas[j] = joints[j] - prevJoints[j];
            }
            delta.setJointDeltas(exprIdx, phase, ConstArrayView<float>{jointDeltas});

            // calculate and set cbs delta
            const auto& correctiveBlendShapes = expression.phases[phase].correctiveBlendShapes;
            const auto meshCount = correctiveBlendShapes.size();
            for (std::size_t meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
                const std::uint16_t remappedMeshIndex = expression.meshIndices[meshIdx];
                const auto prevCorrectiveBlendShapeDeltas =
                    previous.getCorrectiveBlendShapeDeltas(exprIdx, phase, remappedMeshIndex);
                const auto prevCorrectiveBlendShapeVertexIndices =
                    previous.getCorrectiveBlendShapeVertexIndices(exprIdx, phase, remappedMeshIndex);
                // TODO: can we avoid the copying?
                CorrectiveBlendShape correctiveBlendShape = correctiveBlendShapes[meshIdx];
                CorrectiveBlendShape prevCorrectiveBlendShape{prevCorrectiveBlendShapeVertexIndices,
                                                              prevCorrectiveBlendShapeDeltas,
                                                              correctiveBlendShape.getMeshVertexCount(),
                                                              memRes};
                correctiveBlendShape.addWeighted(prevCorrectiveBlendShape, -1.0f);
                correctiveBlendShape.sparsify();
                const auto deltas = correctiveBlendShape.getDeltas();
                const auto vertexIndices = correctiveBlendShape.getVertexIndices();
                delta.setCorrectiveBlendShapeDeltas(exprIdx, phase, remappedMeshIndex, vertexIndices, deltas);
            }
        }
    }
}

void RigImpl::applyDelta(const RigDelta& delta,
                         std::uint16_t sourceExpressionIndex,
                         std::uint16_t sourceExpressionPhase,
                         std::uint16_t targetExpressionIndex,
                         std::uint16_t targetExpressionPhase,
                         DeltaTransferOption option,
                         float multiplier) {
    status.reset();

    if (sourceExpressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Source expression index `%hu` is out of bounds.", sourceExpressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if (targetExpressionIndex >= rawExpressions.size()) {
        const auto message = formatString(memRes, "Target expression index `%hu` is out of bounds.", targetExpressionIndex);
        status.set(InvalidArgumentError, message.c_str());
        return;
    }

    if ((sourceExpressionPhase >= rawExpressions[sourceExpressionIndex].phases.size()) ||
        (targetExpressionPhase >= rawExpressions[targetExpressionIndex].phases.size())) {
        return;
    }

    if (((option == DeltaTransferOption::JointsOnly) || (option == DeltaTransferOption::JointsAndBlendShapes)) &&
        !isDeformationTypeOnly(rawExpressions[targetExpressionIndex], DeformationType::BlendShapesOnly)) {
        const auto srcJoints = delta.getJointDeltas(sourceExpressionIndex, sourceExpressionPhase);
        const auto tgtJoints = getJointsAbsolute(targetExpressionIndex, targetExpressionPhase);
        assert(srcJoints.size() == tgtJoints.size());
        const auto jointCount = srcJoints.size() / jointAttrCount;
        Vector<float> newJoints{jointCount * jointAttrCount, {}, memRes};
        for (std::size_t jntIdx = 0; jntIdx < jointCount; ++jntIdx) {
            for (std::size_t j = 0; j < newJoints.size(); ++j) {
                newJoints[j] = tgtJoints[j] + srcJoints[j] * multiplier;
            }
        }
        setJointsAbsolute(targetExpressionIndex, targetExpressionPhase, ConstArrayView<float>{newJoints});
    }

    if ((option == DeltaTransferOption::BlendShapesOnly) || (option == DeltaTransferOption::JointsAndBlendShapes)) {
        auto& tgtExpression = rawExpressions[targetExpressionIndex];
        auto& tgtCorrectiveBlendShapes = tgtExpression.phases[targetExpressionPhase].correctiveBlendShapes;
        const auto meshCount = static_cast<std::uint16_t>(tgtCorrectiveBlendShapes.size());
        for (std::uint16_t meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
            const auto tgtRemappedMeshIndex = findRemappedMeshIndex(tgtExpression, meshIdx);
            if (tgtRemappedMeshIndex == invalidMeshIndex) {
                continue;
            }
            if (tgtExpression.deformationTypes[tgtRemappedMeshIndex] == DeformationType::JointsOnly) {
                continue;
            }

            const auto srcCorrectiveBlendShapeDeltas =
                delta.getCorrectiveBlendShapeDeltas(sourceExpressionIndex, sourceExpressionPhase, meshIdx);
            const auto srcCorrectiveBlendShapeVertexIndices =
                delta.getCorrectiveBlendShapeVertexIndices(sourceExpressionIndex, sourceExpressionPhase, meshIdx);
            auto& tgtCorrectiveBlendShape = tgtCorrectiveBlendShapes[meshIdx];
            CorrectiveBlendShape srcCorrectiveBlendShape{srcCorrectiveBlendShapeVertexIndices,
                                                         srcCorrectiveBlendShapeDeltas,
                                                         tgtCorrectiveBlendShape.getMeshVertexCount(),
                                                         memRes};
            tgtCorrectiveBlendShape.addWeighted(srcCorrectiveBlendShape, multiplier);
            tgtCorrectiveBlendShape.sparsify();
            calculateSculpt(tgtExpression,
                            targetExpressionPhase,
                            meshIdx,
                            expressionCalculationData,
                            VersionForCalculation::LastClean,
                            VersionForCalculation::Latest,
                            memRes);

            // TODO: Should we put all of the content in this for loop under an if (hasBlendShapes) ?
            const auto hasBlendShapes = [this, meshIdx](const RawExpression& expr) {
                const auto remappedMeshIndex = findRemappedMeshIndex(expr, meshIdx);
                if (remappedMeshIndex == invalidMeshIndex) {
                    return false;
                }
                return (isDeformationType(remappedMeshIndex, expr, DeformationType::JointsAndBlendShapes) ||
                        isDeformationType(remappedMeshIndex, expr, DeformationType::BlendShapesOnly));
            };
            markDirtyExpressionAndDependents(targetExpressionIndex, ModifiedDataType::CorrectiveBlendShape, hasBlendShapes);
            auto dirtiness = expressionTree->getExpressionDirtiness(targetExpressionIndex);
            // Mark sculpts as clean
            dirtiness &= ~ExpressionDirtiness::Sculpt;
            expressionTree->setExpressionDirtiness(targetExpressionIndex, dirtiness);
        }
    }
    // Target expression should be marked as dirty only if the option was to transfer joints only, and the expression is
    // not joints only, i.e. there are corrective blend shapes that are now incorrect. In all other cases, it should be
    // marked as clean.
    if ((option != DeltaTransferOption::JointsOnly) ||
        isDeformationTypeOnly(rawExpressions[targetExpressionIndex], DeformationType::JointsOnly)) {
        expressionTree->setExpressionDirtiness(targetExpressionIndex, ExpressionDirtiness::None);
    }
}

void RigImpl::setJointPruningThreshold(float translationThreshold, float rotationThreshold, float scaleThreshold) {
    exporter.setJointTranslationPruningThreshold(translationThreshold);
    exporter.setJointRotationPruningThreshold(rotationThreshold);
    exporter.setJointScalePruningThreshold(scaleThreshold);
}

void RigImpl::setCorrectiveBlendShapePruningThreshold(float threshold) {
    exporter.setBlendShapeDeltaPruningThreshold(threshold);
}

void RigImpl::exportDNA(DNACalibDNAReader* output) {
    if (output != dnaReader) {
        auto outputImpl = static_cast<DNACalibDNAReaderImpl*>(output);
        outputImpl->setFrom(dnaReader, dna::DataLayer::All, dna::UnknownLayerPolicy::Preserve, outputImpl->getMemoryResource());
    }
    exporter.exportExpressions(expressionCalculationData,
                               ConstArrayView<RawExpression>{rawExpressions},
                               rdfReader,
                               static_cast<DNACalibDNAReaderImpl*>(output));
}

void RigImpl::exportDNA(BoundedIOStream* stream) {
    auto output = makeScoped<DNACalibDNAReader>(dnaReader, memRes);
    exportDNA(output.get());

    auto writer = makeScoped<BinaryStreamWriter>(stream, memRes);
    writer->setFrom(output.get());
    writer->write();
}

MemoryResource* RigImpl::getMemoryResource() {
    return memRes;
}

void RigImpl::markDirtyAll(std::function<bool(const RawExpression&)> condition) {
    for (std::size_t i = 0; i < rawExpressions.size(); ++i) {
        if (condition(rawExpressions[i])) {
            expressionTree->markDirtyExpression(static_cast<std::uint16_t>(i), ModifiedDataType::Neutral);
        }
    }
}

void RigImpl::markDirtyExpressionAndDependents(std::uint16_t expressionIndex,
                                               ModifiedDataType modifiedDataType,
                                               std::function<bool(const RawExpression&)> condition) {
    assert(expressionIndex < rawExpressions.size());
    const auto allDependents = getDependentExpressionIndices(expressionIndex);
    if (condition(rawExpressions[expressionIndex])) {
        expressionTree->markDirtyExpression(expressionIndex, modifiedDataType);
    }
    for (auto idx : allDependents) {
        assert(idx < rawExpressions.size());
        if (condition(rawExpressions[idx])) {
            expressionTree->markDirtyExpression(idx, modifiedDataType);
        }
    }
}

bool RigImpl::isJointAffectedByExpression(std::uint16_t expressionIndex, std::uint16_t jointIndex) {
    assert(expressionIndex < rawExpressions.size());
    const auto& jointsAffectedByExpression = rawExpressions[expressionIndex].affectedJoints;
    return std::find(jointsAffectedByExpression.begin(), jointsAffectedByExpression.end(), jointIndex) !=
           jointsAffectedByExpression.end();
}

}  // namespace dnac2
