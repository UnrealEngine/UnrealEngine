// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE PSDDefinitionWriter {
protected:
    RDFAPI_MEMBER virtual ~PSDDefinitionWriter();

public:
    /**
     * Clears PSD definition data.
     *
     * PSD stands for pose space deformation. It describes how multiple expressions are combined and which corrections have to
     * be applied to specific expression combinations in order to get correct resulting shape.
     * For example, expressions jawOpen and cornerPuller are combined into expression openSmile.
     * Expression openSmile_cmx represents actual combination when both jawOpen and cornerPuller expressions are activated.
     * (openSmile_cmx = jawOpen + cornerPuller)
     * However, simple expression combinations don't always look how we would like them to. That is why we introduce
     * openSmile_tgt, a target expression that represents how that combination should actually look like. Finally, we
     * calculate corrective expression openSmile_cor by subtracting openSmile_cmx from openSmile_tgt. (openSmile_cor =
     * openSmile_tgt - openSmile_cmx) For each PSD definition there exists a corresponding PSD net. In this example, the
     * corresponding PSD net makes sure that each time both jawOpen and cornerPuller are activated, it activates openSmile_cor
     * as well, making sure that openSmile looks correctly. Formula: openSmile_tgt = jawOpen + cornerPuller + openSmile_cor
     * @see PSDNetReader
     */
    virtual void clearPSDDefinitions() = 0;
    /**
     * Set PSD definition name.
     * @param psdDefinitionIndex PSD definition index.
     * @param name PSD definition name.
     * @note PSD definition name has to be unique.
     */
    virtual void setPSDDefinitionName(std::uint16_t psdDefinitionIndex, const char* name) = 0;
    /**
     * Set PSD definition layer.
     *
     * PSDs are organized in multiple layers.
     * Non-PSD expressions are defined as PSD layer 0. For example, expressions like A, B and C.
     * When multiple expressions on PSD level 0 are combined together, resulting expression and its correction will be on PSD
     * layer 1. For example: combination AB = A + B + AB_cor, AC = A + C + AC_cor and BC = B + C + BC_cor. If all three
     * expressions are combined into expression ABC, it will be considered PSD level 2, because corrections are applied on top
     * of other corrections. For example: ABC = A + B + C + AB_cor + AC_cor + BC_cor + ABC_cor. There is no limit to how deep
     * PSD layers can go. MetaHuman has 7 layers of PSDs.
     * @param psdDefinitionIndex PSD definition index.
     * @param layer PSD definition layer.
     */
    virtual void setPSDDefinitionLayer(std::uint16_t psdDefinitionIndex, std::uint16_t layer) = 0;
    /**
     * Set complex expression index.
     * @param psdDefinitionIndex PSD definition index.
     * @param complexExpressionIndex Complex expression index.
     * @see ExpressionWriter
     */
    virtual void setPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                        std::uint16_t complexExpressionIndex) = 0;
    /**
     * Set target expression index.
     * @param psdDefinitionIndex PSD definition index.
     * @param targetExpressionIndex Target expression index.
     * @see ExpressionWriter
     */
    virtual void setPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex, std::uint16_t targetExpressionIndex) = 0;
    /**
     * Set corrective expression index.
     * @param psdDefinitionIndex PSD definition index.
     * @param correctiveExpressionIndex Corrective expression index.
     * @see ExpressionWriter
     */
    virtual void setPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                           std::uint16_t correctiveExpressionIndex) = 0;
};

}  // namespace rdf
