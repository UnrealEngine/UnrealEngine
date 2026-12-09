// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
