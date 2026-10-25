// Copyright Epic Games, Inc. All Rights Reserved.

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Semantics/SemanticProgram.h"

namespace uLang
{
SProgramContext::SProgramContext(const TSRef<CSemanticProgram>& Program)
    : _Program(Program)
{}
}
