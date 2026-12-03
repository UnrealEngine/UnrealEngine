// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/VerseIncPrelude.h"
#include "Compiler/Inc/Semantics/SemanticProgram.h"

namespace VerseInc
{
SProgramContext::SProgramContext(const TSRef<CSemanticProgram>& Program)
    : _Program(Program)
{}
}
