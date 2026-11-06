// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/types/expressions/RawCalculationData.h"

namespace dnac2 {

class ExpressionBuilder {
public:
    ExpressionBuilder(const RigDefinitionReader* rdf, const Reader* dna, MemoryResource* memRes);

    void setIsSparseDNA(bool isSparse);
    void setMetaData();
    void setMeshIndices();
    void setDeformationTypes();
    void setJointsAndCbs();
    Vector<RawExpression> build();

private:
    void setJointDeltas(std::uint16_t expressionIndex, std::uint16_t phaseIndex, std::uint16_t allExpressionPhaseCount);
    void setCbs(std::uint16_t expressionIndex, std::uint16_t phaseIndex);
    void setSculpts(std::uint16_t expressionIndex, std::uint16_t phaseIndex);

private:
    const RigDefinitionReader* rdf;
    const Reader* dna;
    MemoryResource* memRes;
    Vector<RawExpression> expressions;
    bool isSparseDNA;
};

}  // namespace dnac2
