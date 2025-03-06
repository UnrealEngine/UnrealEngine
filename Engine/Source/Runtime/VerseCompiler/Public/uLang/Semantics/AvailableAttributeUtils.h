// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/MathUtils.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Semantics/Attributable.h"
#include <cstdint>

namespace uLang
{
    class CDefinition;
    class CSemanticProgram;

    TOptional<uint64_t> GetAvailableAttributeVersion(const CDefinition& Definition, CSemanticProgram& SemanticProgram);
    TOptional<uint64_t> CalculateCombinedAvailableAttributeVersion(const CDefinition& Definition, CSemanticProgram& SemanticProgram);
    bool IsDefinitionAvailableAtVersion(const CDefinition& Definition, uint64_t Version, CSemanticProgram& SemanticProgram);

    // A utility function that will fabricate an @available attribute for builtin class types.
    // Do not use for types declared in Verse code.
    void AddAvailableAttributeUtil(CAttributable* TargetAttributable, uint64_t Version, CSemanticProgram& SemanticProgram);
}