// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Expression.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ExpressionReader {
protected:
    RDFAPI_MEMBER virtual ~ExpressionReader();

public:
    /**
     * Get expression count.
     * @return Expression count.
     */
    virtual std::uint16_t getExpressionCount() const = 0;
    /**
     * Get expression name.
     * @param expressionIndex Expression index.
     * @return Expression name.
     */
    virtual StringView getExpressionName(std::uint16_t expressionIndex) const = 0;
    /**
     * Get expression type.
     *
     * Expression type can be main, split, complex, target or corrective.
     * Main and target expressions are ones that are scanned and sculpted by artists.
     * Split expressions are created by splitting other expressions using split expression functions.
     * Complex, target and corrective represent PSD expressions, where target is the expression resulting
     * from applying corrective expression on top of the complex expression (multiple activated expressions).
     * @param expressionIndex Expression index.
     * @return Expression type.
     * @see ExpressionType
     */
    virtual ExpressionType getExpressionType(std::uint16_t expressionIndex) const = 0;
    /**
     * Get indication if expression is being exported to the rig.
     *
     * Not all expressions end up in the rig, i.e. DNA. Some expression are proxy expressions that are used in process of
     * character rigging. For example, complex and target expressions are proxy expressions. They are used to calculate
     * corrective expressions which end up being exported to the rig. This indicates if given expression should be exported to
     * the DNA file.
     * @param expressionIndex Expression index.
     * @return Boolean indicating if expression is being exported.
     */
    virtual bool getExpressionExportedToRig(std::uint16_t expressionIndex) const = 0;
    /**
     * Get number of phases for given expression.
     * @param expressionIndex Expression index.
     * @return Expression phase count.
     */
    virtual std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const = 0;

    /**
     * Get the control that drives the given expression.
     * @param expressionIndex Expression index.
     * @return Control index.
     * @see ControlReader
     */
    virtual std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const = 0;

    /**
     * Get array of mesh indices that given expression affects (deforms).
     * @param expressionIndex Expression index.
     * @return Array of mesh indices.
     * @see MeshReader
     */
    virtual ConstArrayView<std::uint16_t> getExpressionMeshIndices(std::uint16_t expressionIndex) const = 0;
    /**
     * Get array of deformation types for a given expression.
     *
     * Expression can deform mesh through either skin or blend shape deformer, or both.
     * Therefore, deformation type can be joints only, blend shapes only or joints and blend shapes.
     * @param expressionIndex Expression index.
     * @return Array of deformation types.
     * @see DeformationType
     */
    virtual ConstArrayView<DeformationType> getExpressionMeshDeformationTypes(std::uint16_t expressionIndex) const = 0;

    /**
     * Get array of animated maps for a given expression.
     *
     * Expression activation can influence a shader. Animated maps describe which animated texture maps are activated in
     * combination with texture masks.
     * @param expressionIndex Expression index.
     * @return Array of animated map indices.
     * @see AnimatedMapReader
     */
    virtual ConstArrayView<std::uint16_t> getExpressionAnimatedMapIndices(std::uint16_t expressionIndex) const = 0;

    /**
     * Get expression function index for a given expression.
     *
     * Some expressions are calculated from other expressions.
     * @param expressionIndex Expression index.
     * @return Expression function index.
     * @see SplitExpressionFunctionReader
     * @see SubtractExpressionFunctionReader
     * @see SumExpressionFunctionReader
     * @see PhaseExpressionFunctionReader
     */
    virtual std::uint16_t getExpressionFunctionIndex(std::uint16_t expressionIndex) const = 0;
    /**
     * Get expression function type for a given expression.
     * @param expressionIndex Expression index.
     * @return Expression function type.
     * @see ExpressionFunctionType
     */
    virtual ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const = 0;

    /**
     * Get indices of regions affected by expression.
     *
     * Each expression affects specific regions rather than the whole face.
     * @param expressionIndex Expression index.
     * @return Array of region indices.
     * @see RegionReader
     */
    virtual ConstArrayView<std::uint16_t> getExpressionRegionIndices(std::uint16_t expressionIndex) const = 0;

    /**
     * Get indices of joints that are affected by expression.
     *
     * Each expression affects a subset of joints belonging to specific regions rather than the whole face.
     * @param expressionIndex Expression index.
     * @return Array of joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const = 0;
};

}  // namespace rdf
