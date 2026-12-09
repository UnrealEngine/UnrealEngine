// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/rig/Export.h"
#include "dnacalib/rig/Rig.h"
#include "dnacalib/rig/RigCache.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionTree.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <functional>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dnac2 {

class RigImpl : public Rig {
public:
    RigImpl(const RigDefinitionReader* rdfReader_, const Reader* dnaReader_, MemoryResource* memRes_);

    std::uint32_t getVertexCount(std::uint16_t meshIndex) const override;
    ConstArrayView<fvec3> getSculpt(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t meshIndex) override;
    void setSculpt(std::uint16_t expressionIndex,
                   std::uint16_t phase,
                   std::uint16_t meshIndex,
                   ConstArrayView<fvec3> vertices) override;
    void setSculpt(std::uint16_t expressionIndex,
                   std::uint16_t phase,
                   std::uint16_t meshIndex,
                   ConstArrayView<float> vertexXs,
                   ConstArrayView<float> vertexYs,
                   ConstArrayView<float> vertexZs) override;
    ConstArrayView<float> getJointAbsolute(std::uint16_t expressionIndex,
                                           std::uint16_t phase,
                                           std::uint16_t jointIndex) const override;
    ConstArrayView<float> getJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase) const override;
    ConstArrayView<float> getJointDelta(std::uint16_t expressionIndex,
                                        std::uint16_t phase,
                                        std::uint16_t jointIndex) const override;
    ConstArrayView<float> getJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase) const override;
    void setJointAbsolute(std::uint16_t expressionIndex,
                          std::uint16_t phase,
                          std::uint16_t jointIndex,
                          ConstArrayView<float> transformation) override;
    void setJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) override;
    void setJointsAbsolute(std::uint16_t expressionIndex,
                           std::uint16_t phase,
                           ConstArrayView<float> translationXs,
                           ConstArrayView<float> translationYs,
                           ConstArrayView<float> translationZs,
                           ConstArrayView<float> rotationXs,
                           ConstArrayView<float> rotationYs,
                           ConstArrayView<float> rotationZs,
                           ConstArrayView<float> scaleXs,
                           ConstArrayView<float> scaleYs,
                           ConstArrayView<float> scaleZs) override;
    void setJointDelta(std::uint16_t expressionIndex,
                       std::uint16_t phase,
                       std::uint16_t jointIndex,
                       ConstArrayView<float> transformation) override;
    void setJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) override;
    void setJointsDelta(std::uint16_t expressionIndex,
                        std::uint16_t phase,
                        ConstArrayView<float> translationXs,
                        ConstArrayView<float> translationYs,
                        ConstArrayView<float> translationZs,
                        ConstArrayView<float> rotationXs,
                        ConstArrayView<float> rotationYs,
                        ConstArrayView<float> rotationZs,
                        ConstArrayView<float> scaleXs,
                        ConstArrayView<float> scaleYs,
                        ConstArrayView<float> scaleZs) override;
    ConstArrayView<std::uint32_t> getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                       std::uint16_t phase,
                                                                       std::uint16_t meshIndex) const override;
    ConstArrayView<fvec3> getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                        std::uint16_t phase,
                                                        std::uint16_t meshIndex) const override;
    void setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                 std::uint16_t phase,
                                 std::uint16_t meshIndex,
                                 ConstArrayView<std::uint32_t> vertexIndices,
                                 ConstArrayView<fvec3> deltas) override;
    void setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                 std::uint16_t phase,
                                 std::uint16_t meshIndex,
                                 ConstArrayView<std::uint32_t> vertexIndices,
                                 ConstArrayView<float> deltaXs,
                                 ConstArrayView<float> deltaYs,
                                 ConstArrayView<float> deltaZs) override;
    ConstArrayView<fvec3> getNeutralMesh(std::uint16_t meshIndex) const override;
    void setNeutralMesh(std::uint16_t meshIndex, ConstArrayView<fvec3> vertices) override;
    void setNeutralMesh(std::uint16_t meshIndex,
                        ConstArrayView<float> vertexXs,
                        ConstArrayView<float> vertexYs,
                        ConstArrayView<float> vertexZs) override;
    ConstArrayView<float> getNeutralJoint(std::uint16_t jointIndex) const override;
    ConstArrayView<float> getNeutralJoints() const override;
    void setNeutralJoint(std::uint16_t jointIndex, ConstArrayView<float> transformation) override;
    void setNeutralJoints(ConstArrayView<float> transformations) override;
    void setNeutralJoints(ConstArrayView<float> translationXs,
                          ConstArrayView<float> translationYs,
                          ConstArrayView<float> translationZs,
                          ConstArrayView<float> rotationXs,
                          ConstArrayView<float> rotationYs,
                          ConstArrayView<float> rotationZs,
                          ConstArrayView<float> scaleXs,
                          ConstArrayView<float> scaleYs,
                          ConstArrayView<float> scaleZs) override;
    void setSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex, ConstArrayView<float> values) override;
    void setSkinWeightJointIndices(std::uint16_t meshIndex,
                                   std::uint32_t vertexIndex,
                                   ConstArrayView<std::uint16_t> jointIndices) override;
    ConstArrayView<float> getSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override;
    ConstArrayView<std::uint16_t> getSkinWeightJointIndices(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override;
    void calculateExpression(std::uint16_t expressionIndex) override;
    void calculateExpressions() override;
    void calculateExpressions(const ExpressionCalculationFilter& filter) override;
    std::uint16_t getExpressionCount() const override;
    ConstArrayView<std::uint16_t> getDependentExpressionIndices(std::uint16_t expressionIndex) const override;
    ConstArrayView<std::uint16_t> getDirtyExpressionIndices() const override;
    ConstArrayView<ExpressionDirtiness> getDirtyExpressionFlags() const override;
    void setDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) override;
    void clearDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) override;
    void calculateDelta(const Rig& previous, RigDelta& delta) const override;
    void applyDelta(const RigDelta& delta,
                    std::uint16_t sourceExpressionIndex,
                    std::uint16_t sourceExpressionPhase,
                    std::uint16_t targetExpressionIndex,
                    std::uint16_t targetExpressionPhase,
                    DeltaTransferOption option,
                    float multiplier) override;
    void setJointPruningThreshold(float translationThreshold, float rotationThreshold, float scaleThreshold) override;
    void setCorrectiveBlendShapePruningThreshold(float threshold) override;
    void exportDNA(DNACalibDNAReader* output) override;
    void exportDNA(BoundedIOStream* stream) override;

    MemoryResource* getMemoryResource();

private:
    std::uint16_t findRemappedMeshIndex(const RawExpression& expression, std::uint16_t meshIndex) const;
    void markDirtyAll(std::function<bool(const RawExpression&)> condition);
    void markDirtyExpressionAndDependents(std::uint16_t expressionIndex,
                                          ModifiedDataType modifiedDataType,
                                          std::function<bool(const RawExpression&)> condition);
    void setSculpt(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t meshIndex, Mesh&& mesh);
    void setJoints(std::uint16_t expressionIndex, std::uint16_t phase, Vector<JointTransformationRad>&& joints);
    void setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                 std::uint16_t phase,
                                 std::uint16_t meshIndex,
                                 CorrectiveBlendShape&& cbs);
    void setNeutralMesh(std::uint16_t meshIndex, Mesh&& neutralMesh);
    void setNeutralJointValues(std::uint16_t jointIndex, ConstArrayView<float> transformation);
    bool isJointInRegion(std::uint16_t jointIndex, std::uint16_t jointGroupIndex);
    bool isJointAffectedByExpression(std::uint16_t expressionIndex, std::uint16_t jointIndex);

private:
    static sc::StatusProvider status;

    MemoryResource* memRes;
    const RigDefinitionReader* rdfReader;
    const Reader* dnaReader;
    Vector<RawExpression> rawExpressions;
    mutable RigCache cache;
    ExpressionCalculationData expressionCalculationData;
    ScopedPtr<ExpressionTree> expressionTree;
    DNAExporter exporter;
};

}  // namespace dnac2
