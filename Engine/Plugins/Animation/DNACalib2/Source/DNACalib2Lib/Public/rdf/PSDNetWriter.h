// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE PSDNetWriter {
protected:
    RDFAPI_MEMBER virtual ~PSDNetWriter();

public:
    /**
     * Clears PSD net data.
     *
     * PSD net defines when and how corrective expressions are activated.
     * Intensity of corrective expression's activation is equal to the product of activations of expressions that
     * are part of the complex expression combination.
     * For example, for expressions A, B and C, PSD definitions AB, AC, BC and ABC are defined.
     * AB_cor expression activation is equal to the product of A and B expression activations. AB_cor = va*A * vb*B.
     * Similarly, ABC_cor expression activation is equal to the product of A, B and C expressions. ABC_cor = va*A * vb*B *
     * vc*C. Multipliers va, vb and vc are per expression weights that could be specified to make one expression more or less
     * dominant. Those multipliers are almost always equal to 1.0. PSD net output activation value is always between 0.0
     * and 1.0.
     * @see PSDDefinitionWriter
     */
    virtual void clearPSDNets() = 0;
    /**
     * Set PSD net name.
     * @param psdNetIndex PSD net index.
     * @param name PSD net name.
     * @note PSD net name has to be unique.
     */
    virtual void setPSDNetName(std::uint16_t psdNetIndex, const char* name) = 0;
    /**
     * Set array of expression indices that are inputs for given PSD net.
     *
     * In the example above (ABC), input expressions are A, B and C.
     * @param psdNetIndex PSD net index.
     * @param inputIndices Array of input expression indices.
     * @param count Input expressions count.
     * @see ExpressionWriter
     */
    virtual void setPSDNetInputExpressionIndices(std::uint16_t psdNetIndex,
                                                 const std::uint16_t* inputIndices,
                                                 std::uint16_t count) = 0;
    /**
     * Set input expression multiplier values for given PSD net.
     *
     * In the example above (ABC), values are defined as va, vb, and vc.
     * @param psdNetIndex PSD net index.
     * @param values Array of values.
     * @param count Values count.
     */
    virtual void setPSDNetValues(std::uint16_t psdNetIndex, const float* values, std::uint16_t count) = 0;
    /**
     * Set output (corrective) expression index for given PSD net.
     *
     * In the example above (ABC), output expression is ABC_cor.
     * @param psdNetIndex PSD net index.
     * @param outputIndex Output expression index.
     * @see ExpressionWriter
     */
    virtual void setPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex, std::uint16_t outputIndex) = 0;
    /**
     * Set PSD definition index for the given PSD net.
     *
     * PSD definition defines how expressions are combined, while PSD net defines when corrective expressions are activated.
     * As a result, for each PSD definition there is one or multiple PSD nets.
     * @param psdNetIndex PSD net index.
     * @param psdDefinitionIndex PSD definition index.
     * @see PSDDefinitionWriter
     */
    virtual void setPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex, std::uint16_t psdDefinitionIndex) = 0;
};

}  // namespace rdf
