// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {

class CombineExpressionFunction : public ExpressionFunction {
public:
    CombineExpressionFunction(MemoryResource* memRes);
    void setDerivedExpression(std::uint16_t derivedExpressionIndex,
                              ConstArrayView<std::uint16_t> splitMapIndices,
                              ConstArrayView<std::uint16_t> splitJointIndices);
    void calculate(const ExpressionCalculationData& expressionCalculationData,
                   ConstArrayView<RawExpression> rawExpressions,
                   RawExpression& outputExpression) const override;
    ConstArrayView<std::uint16_t> getDependencies() const override;

private:
    void calculateJoints(const ExpressionCalculationData& expressionCalculationData,
                         ConstArrayView<RawExpression> rawExpressions,
                         RawExpression& outputExpression) const;
    void calculateCBS(const ExpressionCalculationData& expressionCalculationData,
                      ConstArrayView<RawExpression> rawExpressions,
                      RawExpression& outputExpression) const;

private:
    Vector<std::uint16_t> derivedExpressionIndices;
    Matrix<std::uint16_t> splitMapIndices;
    Matrix<std::uint16_t> splitJointIndices;
    MemoryResource* memRes;
};

}  // namespace dnac2
