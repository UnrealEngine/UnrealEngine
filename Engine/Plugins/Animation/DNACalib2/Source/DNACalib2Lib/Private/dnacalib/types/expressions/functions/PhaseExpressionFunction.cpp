// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/functions/PhaseExpressionFunction.h"

#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

PhaseExpressionFunction::PhaseExpressionFunction(MemoryResource* memRes) :
    expressionIndices{memRes},
    srcPhaseIndices{memRes},
    dstPhaseIndices{memRes} {
}

void PhaseExpressionFunction::addPhaseExpression(std::uint16_t expressionIndex,
                                                 std::uint16_t sourcePhaseIndex,
                                                 std::uint16_t destinationPhaseIndex) {
    expressionIndices.push_back(expressionIndex);
    srcPhaseIndices.push_back(sourcePhaseIndex);
    dstPhaseIndices.push_back(destinationPhaseIndex);
}

void PhaseExpressionFunction::calculate(const ExpressionCalculationData& /*unused*/,
                                        ConstArrayView<RawExpression> rawExpressions,
                                        RawExpression& outputExpression) const {

    assert(expressionIndices.size() == srcPhaseIndices.size());
    assert(expressionIndices.size() == dstPhaseIndices.size());
    for (std::size_t i = {}; i < expressionIndices.size(); ++i) {
        const auto expressionIndex = expressionIndices[i];
        const auto srcPhaseIndex = srcPhaseIndices[i];
        const auto dstPhaseIndex = dstPhaseIndices[i];
        assert(srcPhaseIndex < rawExpressions[expressionIndex].phases.size());
        assert(dstPhaseIndex < outputExpression.phases.size());
        assert(outputExpression.meshIndices == rawExpressions[expressionIndex].meshIndices);
        assert(outputExpression.deformationTypes == rawExpressions[expressionIndex].deformationTypes);
        const auto& srcPhase = rawExpressions[expressionIndex].phases[srcPhaseIndex];
        auto& dstPhase = outputExpression.phases[dstPhaseIndex];
        dstPhase.joints = srcPhase.joints;
        dstPhase.correctiveBlendShapes = srcPhase.correctiveBlendShapes;
        dstPhase.lastCleanJoints = srcPhase.lastCleanJoints;
        dstPhase.lastCleanCorrectiveBlendShapes = srcPhase.lastCleanCorrectiveBlendShapes;
    }
}

ConstArrayView<std::uint16_t> PhaseExpressionFunction::getDependencies() const {
    return ConstArrayView<std::uint16_t>{expressionIndices};
}

}  // namespace dnac2
