// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/expressions/ExpressionCalculationData.h"

namespace dnac2 {

class ExpressionCalculationDataBuilder {
public:
    ExpressionCalculationDataBuilder(const RigDefinitionReader* rdf, const Reader* dna, MemoryResource* memRes);

    void setNeutralMeshes();
    void setNeutralJoints();
    void setSkinWeights();
    void setSplitMaps();
    void setSplitJoints();
    void setJointGroups();
    ExpressionCalculationData build();

private:
    const RigDefinitionReader* rdf;
    const Reader* dna;
    MemoryResource* memRes;
    ExpressionCalculationData expressionCalculationData;
};

}  // namespace dnac2
