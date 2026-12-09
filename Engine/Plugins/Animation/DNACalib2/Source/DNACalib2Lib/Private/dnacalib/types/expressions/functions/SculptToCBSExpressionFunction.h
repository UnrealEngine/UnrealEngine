// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {

class SculptToCBSExpressionFunction : public ExpressionFunction {
public:
    explicit SculptToCBSExpressionFunction(MemoryResource* memRes);
    void calculate(const ExpressionCalculationData& expressionCalculationData,
                   ConstArrayView<RawExpression> rawExpressions,
                   RawExpression& expression) const override;
    ConstArrayView<std::uint16_t> getDependencies() const override;

private:
    MemoryResource* memRes;
};

}  // namespace dnac2
