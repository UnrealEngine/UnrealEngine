// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/rig/DeltaTransferOption.h"
#include "dnacalib/rig/ExpressionCalculationFilter.h"
#include "dnacalib/rig/ExpressionCalculationType.h"
#include "dnacalib/rig/ExpressionDirtiness.h"
#include "dnacalib/rig/RigDelta.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class DNACalibDNAReader;

class DNAC2API_TYPE Rig {
public:
    DNAC2API_MEMBER static const StatusCode InvalidArgumentError;
    DNAC2API_MEMBER static const StatusCode IncompatibleRDFAndDNAError;
    DNAC2API_MEMBER static const StatusCode ExpressionIndexOutOfBounds;
    DNAC2API_MEMBER static const StatusCode ExpressionCyclicDependency;
    DNAC2API_MEMBER static const StatusCode MaximumInfluencePerVertexError;
    DNAC2API_MEMBER static const StatusCode NegativeSkinWeightValuesError;
    DNAC2API_MEMBER static const StatusCode RigDefinitionReaderIsNull;
    DNAC2API_MEMBER static const StatusCode DNAReaderIsNull;
    DNAC2API_MEMBER static const StatusCode InvalidRDFCoordinateSystem;
    DNAC2API_MEMBER static const StatusCode InvalidDNACoordinateSystem;

public:
    DNAC2API_MEMBER static Rig* create(const RigDefinitionReader* rdfReader,
                                       const Reader* dnaReader,
                                       MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER static void destroy(Rig* instance);

protected:
    DNAC2API_MEMBER virtual ~Rig();

public:
    virtual std::uint32_t getVertexCount(std::uint16_t meshIndex) const = 0;

    virtual ConstArrayView<fvec3> getSculpt(std::uint16_t expressionIndex, std::uint16_t phase, std::uint16_t meshIndex) = 0;
    virtual void setSculpt(std::uint16_t expressionIndex,
                           std::uint16_t phase,
                           std::uint16_t meshIndex,
                           ConstArrayView<fvec3> vertices) = 0;
    virtual void setSculpt(std::uint16_t expressionIndex,
                           std::uint16_t phase,
                           std::uint16_t meshIndex,
                           ConstArrayView<float> vertexXs,
                           ConstArrayView<float> vertexYs,
                           ConstArrayView<float> vertexZs) = 0;

    virtual ConstArrayView<float> getJointAbsolute(std::uint16_t expressionIndex,
                                                   std::uint16_t phase,
                                                   std::uint16_t jointIndex) const = 0;
    virtual ConstArrayView<float> getJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase) const = 0;
    virtual ConstArrayView<float> getJointDelta(std::uint16_t expressionIndex,
                                                std::uint16_t phase,
                                                std::uint16_t jointIndex) const = 0;
    virtual ConstArrayView<float> getJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase) const = 0;
    virtual void setJointAbsolute(std::uint16_t expressionIndex,
                                  std::uint16_t phase,
                                  std::uint16_t jointIndex,
                                  ConstArrayView<float> transformation) = 0;
    virtual void setJointsAbsolute(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) = 0;
    virtual void setJointsAbsolute(std::uint16_t expressionIndex,
                                   std::uint16_t phase,
                                   ConstArrayView<float> translationXs,
                                   ConstArrayView<float> translationYs,
                                   ConstArrayView<float> translationZs,
                                   ConstArrayView<float> rotationXs,
                                   ConstArrayView<float> rotationYs,
                                   ConstArrayView<float> rotationZs,
                                   ConstArrayView<float> scaleXs,
                                   ConstArrayView<float> scaleYs,
                                   ConstArrayView<float> scaleZs) = 0;
    virtual void setJointDelta(std::uint16_t expressionIndex,
                               std::uint16_t phase,
                               std::uint16_t jointIndex,
                               ConstArrayView<float> transformation) = 0;
    virtual void setJointsDelta(std::uint16_t expressionIndex, std::uint16_t phase, ConstArrayView<float> transformations) = 0;
    virtual void setJointsDelta(std::uint16_t expressionIndex,
                                std::uint16_t phase,
                                ConstArrayView<float> translationXs,
                                ConstArrayView<float> translationYs,
                                ConstArrayView<float> translationZs,
                                ConstArrayView<float> rotationXs,
                                ConstArrayView<float> rotationYs,
                                ConstArrayView<float> rotationZs,
                                ConstArrayView<float> scaleXs,
                                ConstArrayView<float> scaleYs,
                                ConstArrayView<float> scaleZs) = 0;

    virtual ConstArrayView<std::uint32_t> getCorrectiveBlendShapeVertexIndices(std::uint16_t expressionIndex,
                                                                               std::uint16_t phase,
                                                                               std::uint16_t meshIndex) const = 0;
    virtual ConstArrayView<fvec3> getCorrectiveBlendShapeDeltas(std::uint16_t expressionIndex,
                                                                std::uint16_t phase,
                                                                std::uint16_t meshIndex) const = 0;
    virtual void setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                         std::uint16_t phase,
                                         std::uint16_t meshIndex,
                                         ConstArrayView<std::uint32_t> vertexIndices,
                                         ConstArrayView<fvec3> deltas) = 0;
    virtual void setCorrectiveBlendShape(std::uint16_t expressionIndex,
                                         std::uint16_t phase,
                                         std::uint16_t meshIndex,
                                         ConstArrayView<std::uint32_t> vertexIndices,
                                         ConstArrayView<float> deltaXs,
                                         ConstArrayView<float> deltaYs,
                                         ConstArrayView<float> deltaZs) = 0;

    virtual ConstArrayView<fvec3> getNeutralMesh(std::uint16_t meshIndex) const = 0;
    virtual void setNeutralMesh(std::uint16_t meshIndex, ConstArrayView<fvec3> vertices) = 0;
    virtual void setNeutralMesh(std::uint16_t meshIndex,
                                ConstArrayView<float> vertexXs,
                                ConstArrayView<float> vertexYs,
                                ConstArrayView<float> vertexZs) = 0;

    virtual ConstArrayView<float> getNeutralJoint(std::uint16_t jointIndex) const = 0;
    virtual ConstArrayView<float> getNeutralJoints() const = 0;

    virtual void setNeutralJoint(std::uint16_t jointIndex, ConstArrayView<float> transformation) = 0;
    virtual void setNeutralJoints(ConstArrayView<float> transformations) = 0;
    virtual void setNeutralJoints(ConstArrayView<float> translationXs,
                                  ConstArrayView<float> translationYs,
                                  ConstArrayView<float> translationZs,
                                  ConstArrayView<float> rotationXs,
                                  ConstArrayView<float> rotationYs,
                                  ConstArrayView<float> rotationZs,
                                  ConstArrayView<float> scaleXs,
                                  ConstArrayView<float> scaleYs,
                                  ConstArrayView<float> scaleZs) = 0;

    virtual void setSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex, ConstArrayView<float> values) = 0;
    virtual void setSkinWeightJointIndices(std::uint16_t meshIndex,
                                           std::uint32_t vertexIndex,
                                           ConstArrayView<std::uint16_t> jointIndices) = 0;
    virtual ConstArrayView<float> getSkinWeightValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const = 0;
    virtual ConstArrayView<std::uint16_t> getSkinWeightJointIndices(std::uint16_t meshIndex, std::uint32_t vertexIndex) const = 0;

    virtual void calculateExpression(std::uint16_t expressionIndex) = 0;
    /**
     * @brief Calculate all dirty expressions.
     */
    virtual void calculateExpressions() = 0;
    virtual void calculateExpressions(const ExpressionCalculationFilter& filter) = 0;
    /**
     * @brief Number of expressions.
     */
    virtual std::uint16_t getExpressionCount() const = 0;

    virtual ConstArrayView<std::uint16_t> getDependentExpressionIndices(std::uint16_t expressionIndex) const = 0;
    /**
     * @brief Indices of expressions currently marked as dirty.
     */
    virtual ConstArrayView<std::uint16_t> getDirtyExpressionIndices() const = 0;
    /**
     * @brief Dirty flags of expressions currently marked as dirty.
     * @note These correspond to indices from getDirtyExpressionIndices().
     */
    virtual ConstArrayView<ExpressionDirtiness> getDirtyExpressionFlags() const = 0;

    /**
     * @brief Mark expressions as dirty.
     *
     * @param expressionIndices
     *     Indices of expressions to be marked as dirty.
     * @note
     *     This will mark as dirty only the exact expressions that are specified, without marking dependents dirty as well.
     */
    virtual void setDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) = 0;

    /**
     * @brief Mark expressions as not dirty.
     *
     * @param expressionIndices
     *     Indices of expressions to be marked as clean.
     * @note
     *     This will clear dirtiness of only the exact expressions that are specified, without clearing dependents as well.
     */
    virtual void clearDirtyExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) = 0;

    /**
     * @brief Calculate deltas for joints and CBSs between current and previous rig states and write them in a RigDelta object.
     *
     * @param previous
     *     Previous rig object to calculate the delta to.
     * @param delta
     *     RigDelta object containing calculated deltas.
     */
    virtual void calculateDelta(const Rig& previous, RigDelta& delta) const = 0;

    /**
     * @brief Apply calculated delta to current rig state.
     *
     * @param delta
     *     Previously calculated delta that's applied to current rig.
     */
    virtual void applyDelta(const RigDelta& delta,
                            std::uint16_t sourceExpressionIndex,
                            std::uint16_t sourceExpressionPhase,
                            std::uint16_t targetExpressionIndex,
                            std::uint16_t targetExpressionPhase,
                            DeltaTransferOption option,
                            float multiplier) = 0;
    /**
     * @brief Set the threshold value below which joint deltas will be pruned during the export process.
     * @param translationThreshold
     *     The threshold to be used for pruning joint translation values only.
     * @param rotationThreshold
     *     The threshold to be used for pruning joint rotation values only.
     * @param scaleThreshold
     *     The threshold to be used for pruning joint scale values only.
     */
    virtual void setJointPruningThreshold(float translationThreshold, float rotationThreshold, float scaleThreshold) = 0;
    /**
     * @brief Set the threshold value below which corrective blend shapes will be pruned during the export process.
     * @param threshold
     *     The threshold to be used for pruning corrective blend shapes.
     */
    virtual void setCorrectiveBlendShapePruningThreshold(float threshold) = 0;
    /**
     * @brief Export the DNA file contents into the given DNACalibDNAReader.
     * @param output
     *     The DNACalibDNAReader instance into which the DNA is to be exported.
     */
    virtual void exportDNA(DNACalibDNAReader* output) = 0;
    /**
     * @brief Export the DNA file contents into the given stream.
     * @param stream
     *     The stream instance into which the DNA is to be written.
     */
    virtual void exportDNA(BoundedIOStream* stream) = 0;
};

}  // namespace dnac2

namespace pma {

template<>
struct DefaultInstanceCreator<dnac2::Rig> {
    using type = FactoryCreate<dnac2::Rig>;
};

template<>
struct DefaultInstanceDestroyer<dnac2::Rig> {
    using type = FactoryDestroy<dnac2::Rig>;
};

}  // namespace pma
