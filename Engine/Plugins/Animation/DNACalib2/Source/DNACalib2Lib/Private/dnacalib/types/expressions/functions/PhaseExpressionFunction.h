// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {

class PhaseExpressionFunction : public ExpressionFunction {
public:
    explicit PhaseExpressionFunction(MemoryResource* memRes);
    void addPhaseExpression(std::uint16_t expressionIndex, std::uint16_t sourcePhaseIndex, std::uint16_t destinationPhaseIndex);
    void calculate(const ExpressionCalculationData& expressionCalculationData,
                   ConstArrayView<RawExpression> rawExpressions,
                   RawExpression& outputExpression) const override;
    ConstArrayView<std::uint16_t> getDependencies() const override;

private:
    Vector<std::uint16_t> expressionIndices;
    Vector<std::uint16_t> srcPhaseIndices;
    Vector<std::uint16_t> dstPhaseIndices;
};

}  // namespace dnac2
