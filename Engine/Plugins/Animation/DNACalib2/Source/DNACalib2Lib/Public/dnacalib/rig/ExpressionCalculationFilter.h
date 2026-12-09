// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/rig/ExpressionCalculationType.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class ExpressionCalculationFilter {
public:
    DNAC2API explicit ExpressionCalculationFilter(MemoryResource* memRes = nullptr);
    DNAC2API ~ExpressionCalculationFilter();

    DNAC2API ExpressionCalculationFilter(const ExpressionCalculationFilter&);
    DNAC2API ExpressionCalculationFilter& operator=(const ExpressionCalculationFilter&);

    DNAC2API ExpressionCalculationFilter(ExpressionCalculationFilter&&) noexcept;
    DNAC2API ExpressionCalculationFilter& operator=(ExpressionCalculationFilter&&) noexcept;

    DNAC2API void setExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices);
    DNAC2API void setMaxPSDLevel(std::uint16_t maxPSDLevel);
    DNAC2API void setExpressionCalculationType(ExpressionCalculationType calculationType);

    DNAC2API ConstArrayView<std::uint16_t> getExpressionIndices() const;
    DNAC2API std::uint16_t getMaxPSDLevel() const;
    DNAC2API ExpressionCalculationType getExpressionCalculationType() const;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
