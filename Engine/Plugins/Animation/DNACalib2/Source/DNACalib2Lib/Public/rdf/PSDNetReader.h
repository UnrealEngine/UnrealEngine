// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE PSDNetReader {
protected:
    RDFAPI_MEMBER virtual ~PSDNetReader();

public:
    /**
     * Get PSD net count.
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
     * @return PSD net count.
     * @see PSDDefinitionReader
     */
    virtual std::uint16_t getPSDNetCount() const = 0;
    /**
     * Get PSD net name.
     * @param psdNetIndex PSD net index.
     * @return PSD net name.
     */
    virtual StringView getPSDNetName(std::uint16_t psdNetIndex) const = 0;
    /**
     * Get array of expression indices that are inputs for given PSD net.
     *
     * In the example above (ABC), input expressions are A, B and C.
     * @param psdNetIndex PSD net index.
     * @return Array of input expression indices.
     * @see ExpressionReader
     */
    virtual ConstArrayView<std::uint16_t> getPSDNetInputExpressionIndices(std::uint16_t psdNetIndex) const = 0;
    /**
     * Get input expression multiplier values for given PSD net.
     *
     * In the example above (ABC), values are defined as va, vb, and vc.
     * @param psdNetIndex PSD net index.
     * @return Array of values.
     */
    virtual ConstArrayView<float> getPSDNetValues(std::uint16_t psdNetIndex) const = 0;
    /**
     * Get output (corrective) expression index for given PSD net.
     *
     * In the example above (ABC), output expression is ABC_cor.
     * @param psdNetIndex PSD net index.
     * @return Output expression index.
     * @see ExpressionReader
     */
    virtual std::uint16_t getPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex) const = 0;
    /**
     * Get PSD definition index for the given PSD net.
     *
     * PSD definition defines how expressions are combined, while PSD net defines when corrective expressions are activated.
     * As a result, for each PSD definition there is one or multiple PSD nets.
     * @param psdNetIndex PSD net index.
     * @return PSD definition index.
     * @see PSDDefinitionReader
     */
    virtual std::uint16_t getPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex) const = 0;
};

}  // namespace rdf
