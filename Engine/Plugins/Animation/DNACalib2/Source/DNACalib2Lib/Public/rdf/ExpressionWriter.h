// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Expression.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ExpressionWriter {
protected:
    RDFAPI_MEMBER virtual ~ExpressionWriter();

public:
    /**
     * Clears expression data.
     */
    virtual void clearExpressions() = 0;
    /**
     * Set expression name.
     * @param expressionIndex Expression index.
     * @param name Expression name.
     * @note Expression name has to be unique.
     */
    virtual void setExpressionName(std::uint16_t expressionIndex, const char* name) = 0;
    /**
     * Set expression type.
     *
     * Expression type can be main, split, complex, target or corrective.
     * Main and target expressions are ones that are scanned and sculpted by artists.
     * Split expressions are created by splitting other expressions using split expression functions.
     * Complex, target and corrective represent PSD expressions, where target is the expression resulting
     * from applying corrective expression on top of the complex expression (multiple activated expressions).
     * @param expressionIndex Expression index.
     * @param type Expression type.
     * @see ExpressionType
     */
    virtual void setExpressionType(std::uint16_t expressionIndex, ExpressionType type) = 0;
    /**
     * Set indication if expression is being exported to the rig.
     *
     * Not all expressions end up in the rig, i.e. DNA. Some expression are proxy expressions that are used in process of
     * character rigging. For example, complex and target expressions are proxy expressions. They are used to calculate
     * corrective expressions which end up being exported to the rig. This indicates if given expression should be exported to
     * the DNA file.
     * @param expressionIndex Expression index.
     * @param isExported Boolean indicating if expression is being exported.
     */
    virtual void setExpressionExportedToRig(std::uint16_t expressionIndex, bool isExported) = 0;
    /**
     * Set expression number of phases.
     * @param expressionIndex Expression index.
     * @param phaseCount Expression phase count.
     */
    virtual void setExpressionPhaseCount(std::uint16_t expressionIndex, std::uint16_t phaseCount) = 0;

    /**
     * Set the control that drives expression.
     * @param expressionIndex Expression index.
     * @param controlIndex Control index.
     * @see ControlWriter
     */
    virtual void setExpressionControlIndex(std::uint16_t expressionIndex, std::uint16_t controlIndex) = 0;

    /**
     * Set array of mesh indices that given expression affects (deforms).
     * @param expressionIndex Expression index.
     * @param meshIndices Array of mesh indices.
     * @param count Mesh indices count.
     * @see MeshWriter
     */
    virtual void setExpressionMeshIndices(std::uint16_t expressionIndex,
                                          const std::uint16_t* meshIndices,
                                          std::uint16_t count) = 0;
    /**
     * Set array of deformation types for a given expression.
     *
     * Expression can deform mesh through either skin or blend shape deformer, or both.
     * Therefore, deformation type can be joints only, blend shapes only or joints and blend shapes.
     * @param expressionIndex Expression index.
     * @param deformationTypes Array of deformation types.
     * @param count Deformation types count.
     * @see DeformationType
     */
    virtual void setExpressionMeshDeformationTypes(std::uint16_t expressionIndex,
                                                   const DeformationType* deformationTypes,
                                                   std::uint16_t count) = 0;

    /**
     * Set array of animated maps for a given expression.
     *
     * Expression activation can influence a shader. Animated maps describe which animated texture maps are activated in
     * combination with texture masks.
     * @param expressionIndex Expression index.
     * @param animatedMapIndices Array of animated map indices.
     * @param count Animated map indices count.
     * @see AnimatedMapWriter
     */
    virtual void setExpressionAnimatedMapIndices(std::uint16_t expressionIndex,
                                                 const std::uint16_t* animatedMapIndices,
                                                 std::uint16_t count) = 0;

    /**
     * Set expression function index for a given expression.
     *
     * Some expressions are calculated from other expressions.
     * @param expressionIndex Expression index.
     * @param functionIndex Expression function index.
     * @see SplitExpressionFunctionWriter
     * @see SubtractExpressionFunctionWriter
     * @see SumExpressionFunctionWriter
     * @see PhaseExpressionFunctionWriter
     */
    virtual void setExpressionFunctionIndex(std::uint16_t expressionIndex, std::uint16_t functionIndex) = 0;
    /**
     * Set expression function type for a given expression.
     * @param expressionIndex Expression index.
     * @param functionType Expression function type.
     * @see ExpressionFunctionType
     */
    virtual void setExpressionFunctionType(std::uint16_t expressionIndex, ExpressionFunctionType functionType) = 0;

    /**
     * Set expression region indices.
     *
     * Each expression affects specific regions rather than the whole face.
     * @param expressionIndex Expression index.
     * @param regionIndices Array of region indices.
     * @param count Region indices count.
     * @see RegionWriter
     */
    virtual void setExpressionRegionIndices(std::uint16_t expressionIndex,
                                            const std::uint16_t* regionIndices,
                                            std::uint16_t count) = 0;
};

}  // namespace rdf
