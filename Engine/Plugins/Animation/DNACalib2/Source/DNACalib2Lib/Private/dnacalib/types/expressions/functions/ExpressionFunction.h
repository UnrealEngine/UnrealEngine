// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/types/expressions/RawCalculationData.h"

namespace dnac2 {

struct ExpressionCalculationData;

class ExpressionFunction {
public:
    virtual ~ExpressionFunction();
    virtual void calculate(const ExpressionCalculationData& expressionCalculationData,
                           ConstArrayView<RawExpression> rawExpressions,
                           RawExpression& outputExpression) const = 0;
    virtual ConstArrayView<std::uint16_t> getDependencies() const = 0;
};

}  // namespace dnac2
