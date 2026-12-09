// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/rig/ExpressionCalculationFilter.h"

#include "dnacalib/TypeDefs.h"
#include <cstdint>

namespace dnac2 {

class ExpressionCalculationFilter::Impl {

public:
    explicit Impl(MemoryResource* memRes) :
        expressionIndices{memRes},
        calculationType{ExpressionCalculationType::JointAndCBS},
        maxPSDLevel{std::numeric_limits<std::uint16_t>::max()} {
    }

    Impl(const Impl&) = default;
    Impl& operator=(const Impl&) = default;

    Impl(Impl&&) = default;
    Impl& operator=(Impl&&) = default;

    void setExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices_) {
        expressionIndices.assign(expressionIndices_.begin(), expressionIndices_.end());
    }

    ConstArrayView<std::uint16_t> getExpressionIndices() const {
        return ConstArrayView<std::uint16_t>{expressionIndices};
    }

    void setMaxPSDLevel(std::uint16_t maxPSDLevel_) {
        maxPSDLevel = maxPSDLevel_;
    }

    std::uint16_t getMaxPSDLevel() const {
        return maxPSDLevel;
    }

    ExpressionCalculationType getExpressionCalculationType() const {
        return calculationType;
    }

    void setExpressionCalculationType(ExpressionCalculationType type) {
        calculationType = type;
    }

private:
    Vector<std::uint16_t> expressionIndices;
    ExpressionCalculationType calculationType;
    std::uint16_t maxPSDLevel;
};

ExpressionCalculationFilter::ExpressionCalculationFilter(MemoryResource* memRes) :
    pImpl{makeScoped<Impl>(memRes)} {
}

ExpressionCalculationFilter::~ExpressionCalculationFilter() = default;
ExpressionCalculationFilter::ExpressionCalculationFilter(ExpressionCalculationFilter&&) noexcept = default;
ExpressionCalculationFilter& ExpressionCalculationFilter::operator=(ExpressionCalculationFilter&&) noexcept = default;

ExpressionCalculationFilter::ExpressionCalculationFilter(const ExpressionCalculationFilter& other) :
    pImpl{makeScoped<Impl>(*other.pImpl)} {
}

ExpressionCalculationFilter& ExpressionCalculationFilter::operator=(const ExpressionCalculationFilter& other) {
    ExpressionCalculationFilter temp{other};
    *this = std::move(temp);
    return *this;
}

void ExpressionCalculationFilter::setExpressionIndices(ConstArrayView<std::uint16_t> expressionIndices) {
    pImpl->setExpressionIndices(expressionIndices);
}

void ExpressionCalculationFilter::setMaxPSDLevel(std::uint16_t maxPSDLevel) {
    pImpl->setMaxPSDLevel(maxPSDLevel);
}

void ExpressionCalculationFilter::setExpressionCalculationType(ExpressionCalculationType calculationType) {
    pImpl->setExpressionCalculationType(calculationType);
}

ConstArrayView<std::uint16_t> ExpressionCalculationFilter::getExpressionIndices() const {
    return pImpl->getExpressionIndices();
}

std::uint16_t ExpressionCalculationFilter::getMaxPSDLevel() const {
    return pImpl->getMaxPSDLevel();
}

ExpressionCalculationType ExpressionCalculationFilter::getExpressionCalculationType() const {
    return pImpl->getExpressionCalculationType();
}

}  // namespace dnac2
