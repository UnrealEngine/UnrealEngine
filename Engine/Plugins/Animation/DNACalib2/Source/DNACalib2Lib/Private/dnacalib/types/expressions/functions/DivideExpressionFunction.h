// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {

class DivideExpressionFunction : public ExpressionFunction {
public:
    DivideExpressionFunction(std::uint16_t sourceExpressionIndex,
                             ConstArrayView<std::uint16_t> splitMapIndices,
                             ConstArrayView<std::uint16_t> splitJointIndices,
                             MemoryResource* memRes);
    void calculate(const ExpressionCalculationData& expressionCalculationData,
                   ConstArrayView<RawExpression> rawExpressions,
                   RawExpression& outputExpression) const override;
    ConstArrayView<std::uint16_t> getDependencies() const override;

private:
    void calculateJoints(const ExpressionCalculationData& expressionCalculationData,
                         const RawExpression& sourceExpression,
                         RawExpression& outputExpression) const;

    void calculateCBS(const ExpressionCalculationData& expressionCalculationData,
                      const RawExpression& sourceExpression,
                      RawExpression& outputExpression) const;

private:
    std::uint16_t sourceExpressionIndex;
    Vector<std::uint16_t> splitMapIndices;
    Vector<std::uint16_t> splitJointIndices;
};

}  // namespace dnac2
