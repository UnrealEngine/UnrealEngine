// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

#include <array>

namespace dnac2 {

class SubtractExpressionFunction : public ExpressionFunction {
public:
    SubtractExpressionFunction(std::uint16_t minuendExpressionIndex,
                               std::uint16_t subtrahendExpressionIndex,
                               float minuendMultiplier,
                               float subtrahendMultiplier);
    void calculate(const ExpressionCalculationData& expressionCalculationData,
                   ConstArrayView<RawExpression> rawExpressions,
                   RawExpression& outputExpression) const override;
    ConstArrayView<std::uint16_t> getDependencies() const override;

private:
    std::array<uint16_t, 2u> expressionIndices;
    std::array<float, 2u> expressionMultipliers;
};

}  // namespace dnac2
