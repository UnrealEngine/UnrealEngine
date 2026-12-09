// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitExpressionFunctionReader {
protected:
    RDFAPI_MEMBER virtual ~SplitExpressionFunctionReader();

public:
    /**
     * Get split expression function count.
     *
     * Split expression function is used for splitting an expression into multiple expressions.
     * For example split expression function would split main expression cornerPuller into cornerPuller_L and cornerPuller_R,
     * by splitting both joints and geometry vertices to the left and right side.
     * Each resulting expression (cornerPuller_L and cornerPuller_R) points to its split expression function.
     *
     * Class dependencies:
     * Expression -> SplitExpressionFunction --> SplitMap(s) -> Mesh
     *                                       |-> SplitJoint(s) -> JointGroup
     * @return Split expression function count.
     */
    virtual std::uint16_t getSplitExpressionFunctionCount() const = 0;
    /**
     * Get source expression for a given split function index.
     *
     * Source expression is the expression from which this expression is calculated.
     * For example expression cornerPuller_L would have split expression function that points to source expression
     * cornerPuller.
     * @param functionIndex Split expression function index.
     * @return Source expression index.
     * @see ExpressionReader
     */
    virtual std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const = 0;
    /**
     * Get array of split map indices that belong to given split expression function.
     *
     * Split maps are applied to the source expression in order to mask out parts of the mesh deformation (per vertex) that
     * are not needed. If split expression function has more than one split map, split maps are applied one after another
     * making it a cumulative product. Formula: split_expression_vtx = source_expression_vtx * mask_1 * mask_2 * ... * mask_n
     * @param functionIndex Split expression function index.
     * @return Array of split map indices.
     * @see SplitMapReader
     */
    virtual ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex) const = 0;
    /**
     * Get array of split joint indices that belong to given split expression function.
     *
     * Split joints are applied to the source expression in order to mask out parts of the joint animation that is not needed.
     * If split expression function has more than one split joints, split joints are applied one after another making it a
     * cumulative sum. Formula: split_expression_jnt = sum[source_expression_jnt * split_joints_multiplier_n *
     * split_joints_group_n]
     * @param functionIndex Split expression function index.
     * @return Array of split joints indices.
     * @see SplitJointsReader
     */
    virtual ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex) const = 0;
};

class RDFAPI_TYPE SubtractExpressionFunctionReader {
protected:
    RDFAPI_MEMBER virtual ~SubtractExpressionFunctionReader();

public:
    /**
     * Get subtract expression function count.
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
     * @return Subtract expression function count.
     */
    virtual std::uint16_t getSubtractExpressionFunctionCount() const = 0;
    /**
     * Get minuend expression for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @return Minuend expression index.
     * @see ExpressionReader
     */
    virtual std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const = 0;
    /**
     * Get subtrahend expression for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @return Subtrahend expression index.
     * @see ExpressionReader
     */
    virtual std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const = 0;
    /**
     * Get minuend multiplier for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @return Minuend multiplier.
     */
    virtual float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const = 0;
    /**
     * Get subtrahend multiplier for a given subtract function index.
     * @param functionIndex Subtract expression function index.
     * @return Subtrahend multiplier.
     */
    virtual float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const = 0;
};

class RDFAPI_TYPE SumExpressionFunctionReader {
protected:
    RDFAPI_MEMBER virtual ~SumExpressionFunctionReader();

public:
    /**
     * Get sum expression function count.
     *
     * Sum expression function is used for calculating the sum of multiple expressions.
     * This corresponds to activating multiple expressions with certain intensities.
     * For example, sum is usually used for calculating complex expressions, such as openSmile = 1.0 * jawOpen + 1.0 *
     * cornerPuller. Resulting sum expression would be pointing to its sum expression function. Formula: result_expression =
     * sum[multiplier_n * expression_n]
     *
     * Class dependencies:
     * Expression -> SumExpressionFunction --> Expression(s)
     * @return Sum expression function count.
     */
    virtual std::uint16_t getSumExpressionFunctionCount() const = 0;
    /**
     * Get expression indices for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @return Array of expression indices.
     * @see ExpressionReader
     */
    virtual ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const = 0;
    /**
     * Get expression multipliers for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @return Array of expression multipliers.
     */
    virtual ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const = 0;
    /**
     * Get expression indices including corrective expressions for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @return Array of expression indices including corrective expressions.
     * @see ExpressionReader
     */
    virtual ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t functionIndex) const = 0;
    /**
     * Get expression multipliers including corrective expressions for a given sum function index.
     * @param functionIndex Sum expression function index.
     * @return Array of expression multipliers including corrective expressions.
     */
    virtual ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const = 0;
};

class RDFAPI_TYPE PhaseExpressionFunctionReader {
protected:
    RDFAPI_MEMBER virtual ~PhaseExpressionFunctionReader();

public:
    /**
     * Get phase expression function count.
     *
     * Phase expression function is used to make a connection between multiple phases of a single expression.
     * For example, neck_swallow expression is a seqential expression, meaning it has multiple phases. Each phase
     * is an expression on its own, such as neck_swallow_ph1, neck_swallow_ph2, etc.
     * Phase expression (neck_swallow_ph1) would be pointing to its phase expression function, where
     * neck_swallow expression is the source expression.
     *
     * Class dependencies:
     * Expression -> PhaseExpressionFunction --> Expression
     * @return Phase expression function count.
     */
    virtual std::uint16_t getPhaseExpressionFunctionCount() const = 0;
    /**
     * Get source expression for a given phase function index.
     *
     * Source expression is the main expression from which this expression is copied.
     * For example, expression neck_swallow_ph1 would have phase expression function that points to source expression
     * neck_swallow.
     * @param functionIndex Phase expression function index.
     * @return Source expression index.
     * @see ExpressionReader
     */
    virtual std::uint16_t getPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const = 0;
    /**
     * Get phase number for a given phase function index.
     *
     * Number corresponding to the expression phase.
     * For example, expression neck_swallow_ph1 would have phase equal to 0 (zero-based index).
     * @param functionIndex Phase expression function index.
     * @return Expression phase.
     */
    virtual std::uint16_t getPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex) const = 0;
};

}  // namespace rdf
