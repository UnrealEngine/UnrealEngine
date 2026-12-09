// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitExpressionFunctionWriter {
protected:
    RDFAPI_MEMBER virtual ~SplitExpressionFunctionWriter();

public:
    /**
     * Clears split expression function data.
     *
     * Split expression function is used for splitting an expression into multiple expressions.
     * For example split expression function would split main expression cornerPuller into cornerPuller_L and cornerPuller_R,
     * by splitting both joints and geometry vertices to the left and right side.
     * Each resulting expression (cornerPuller_L and cornerPuller_R) points to its split expression function.
     *
     * Class dependencies:
     * Expression -> SplitExpressionFunction --> SplitMap(s) -> Mesh
     *                                       |-> SplitJoint(s) -> JointGroup
     */
    virtual void clearSplitExpressionFunctions() = 0;
    /**
     * Set source expression for a given split function index.
     *
     * Source expression is the expression from which this expression is calculated.
     * For example expression cornerPuller_L would have split expression function that points to source expression
     * cornerPuller.
     * @param functionIndex Split expression function index.
     * @param sourceExpressionIndex Source expression index.
     * @see ExpressionWriter
     */
    virtual void setSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                                 std::uint16_t sourceExpressionIndex) = 0;
    /**
     * Set array of split map indices that belong to given split expression function.
     *
     * Split maps are applied to the source expression in order to mask out parts of the mesh deformation (per vertex) that
     * are not needed. If split expression function has more than one split map, split maps are applied one after another
     * making it a cumulative product. Formula: split_expression_vtx = source_expression_vtx * mask_1 * mask_2 * ... * mask_n
     * @param functionIndex Split expression function index.
     * @param splitMapIndices Array of split map indices.
     * @param count Split map indices count.
     * @see SplitMapWriter
     */
    virtual void setSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex,
                                                           const std::uint16_t* splitMapIndices,
                                                           std::uint16_t count) = 0;
    /**
     * Set array of split joint indices that belong to given split expression function.
     *
     * Split joints are applied to the source expression in order to mask out parts of the joint animation that is not needed.
     * If split expression function has more than one split joints, split joints are applied one after another making it a
     * cumulative sum. Formula: split_expression_jnt = sum[source_expression_jnt * split_joints_multiplier_n *
     * split_joints_group_n]
     * @param functionIndex Split expression function index.
     * @param splitJointsIndices Array of split joints indices.
     * @param count Split joints indices count.
     * @see SplitJointsWriter
     */
    virtual void setSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex,
                                                              const std::uint16_t* splitJointsIndices,
                                                              std::uint16_t count) = 0;
};

class RDFAPI_TYPE SubtractExpressionFunctionWriter {
protected:
    RDFAPI_MEMBER virtual ~SubtractExpressionFunctionWriter();

public:
    /**
     * Clears subtract expression function data.
     *
     * Subtract expression function is used for subtracting one expression from another.
     * For example subtract expression function would subtract complex expression brow_raise_cmx from target expression
     * brow_raise_tgt in order to get corrective expression brow_raise_cor. This means that when the corrective expression is
     * added to the complex expression, result will be equal to the target expression. Resulting corrective expression
     * (brow_raise_cor) would be pointing to its subtract expression function. Formula: result_expression = minuend_multiplier
     * * minuend_expression - subtrahend_multiplier * subtrahend_expression
     *
     * Class dependencies:
     * Expression -> SubtractExpressionFunction --> Expression (minuend)
     *                                          |-> Expression (subtrahend)
     */
    virtual void clearSubtractExpressionFunctions() = 0;
    /**
     * Set minuend expression for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @param minuendExpressionIndex Minuend expression index.
     * @see ExpressionReader
     */
    virtual void setSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex,
                                                                     std::uint16_t minuendExpressionIndex) = 0;
    /**
     * Set subtrahend expression for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @param subtrahendExpressionIndex Subtrahend expression index.
     * @see ExpressionReader
     */
    virtual void setSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex,
                                                                        std::uint16_t subtrahendExpressionIndex) = 0;
    /**
     * Set minuend multiplier for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @param minuendMultiplier Minuend multiplier.
     */
    virtual void setSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex, float minuendMultiplier) = 0;
    /**
     * Set subtrahend multiplier for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @param subtrahendMultiplier Subtrahend multiplier.
     */
    virtual void setSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex, float subtrahendMultiplier) = 0;
};

class RDFAPI_TYPE SumExpressionFunctionWriter {
protected:
    RDFAPI_MEMBER virtual ~SumExpressionFunctionWriter();

public:
    /**
     * Clears sum expression function data.
     *
     * Sum expression function is used for calculating the sum of multiple expressions.
     * This corresponds to activating multiple expressions with certain intensities.
     * For example, sum is usually used for calculating complex expressions, such as openSmile = 1.0 * jawOpen + 1.0 *
     * cornerPuller. Resulting sum expression would be pointing to its sum expression function. Formula: result_expression =
     * sum[multiplier_n * expression_n]
     *
     * Class dependencies:
     * Expression -> SumExpressionFunction --> Expression(s)
     */
    virtual void clearSumExpressionFunctions() = 0;
    /**
     * Set expression indices for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @param expressionIndices Array of expression indices.
     * @param count Expression indices count.
     * @see ExpressionWriter
     */
    virtual void setSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex,
                                                           const std::uint16_t* expressionIndices,
                                                           std::uint16_t count) = 0;
    /**
     * Set expression multipliers for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @param multipliers Array of expression multipliers.
     * @param count Expression multipliers count.
     */
    virtual void setSumExpressionFunctionMultipliers(std::uint16_t functionIndex,
                                                     const float* multipliers,
                                                     std::uint16_t count) = 0;
};

class RDFAPI_TYPE PhaseExpressionFunctionWriter {
protected:
    RDFAPI_MEMBER virtual ~PhaseExpressionFunctionWriter();

public:
    /**
     * Clears phase expression function data.
     *
     * Phase expression function is used to make a connection between multiple phases of a single expression.
     * For example, neck_swallow expression is a seqential expression, meaning it has multiple phases. Each phase
     * is an expression on its own, such as neck_swallow_ph1, neck_swallow_ph2, etc.
     * Phase expression (neck_swallow_ph1) would be pointing to its phase expression function, where
     * neck_swallow expression is the source expression.
     *
     * Class dependencies:
     * Expression -> PhaseExpressionFunction --> Expression
     */
    virtual void clearPhaseExpressionFunctions() = 0;
    /**
     * Set source expression for a given phase function index.
     *
     * Source expression is the main expression from which this expression is copied.
     * For example, expression neck_swallow_ph1 would have phase expression function that points to source expression
     * neck_swallow.
     * @param functionIndex Phase expression function index.
     * @param sourceExpressionIndex Source expression index.
     * @see ExpressionWriter
     */
    virtual void setPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                                 std::uint16_t sourceExpressionIndex) = 0;
    /**
     * Set phase number for a given phase function index.
     *
     * Number corresponding to the expression phase.
     * For example, expression neck_swallow_ph1 would have phase equal to 0 (zero-based index).
     * @param functionIndex Phase expression function index.
     * @param sourceExpressionPhase Expression phase.
     */
    virtual void setPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex,
                                                                 std::uint16_t sourceExpressionPhase) = 0;
};

}  // namespace rdf
