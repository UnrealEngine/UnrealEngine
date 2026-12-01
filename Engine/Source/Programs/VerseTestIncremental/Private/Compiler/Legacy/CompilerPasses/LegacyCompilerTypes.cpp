// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"

namespace VerseLegacy
{
SProgramContext::SProgramContext(const TSRef<CSemanticProgram>& Program)
    : _Program(Program)
{}
}
