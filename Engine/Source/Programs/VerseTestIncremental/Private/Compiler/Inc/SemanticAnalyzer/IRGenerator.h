// Copyright Epic Games, Inc. All Rights Reserved.
// uLang IR Generator Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Text/Symbol.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/CompilerPasses/SemanticAnalyzerPassUtils.h"

namespace VerseInc
{

class CSemanticProgram;
class CDiagnostics;
class CIrGeneratorImpl;

/// Stand-alone IR generator, use _AstProject to fill in _IrProject in CSemanticProgram
bool GenerateIr(const TSRef<CSemanticProgram>& Program, const TSRef<CDiagnostics>& Diagnostics, SBuildParams::EWhichVM TargetVM, EVerseDialect Dialect);

} // namespace uLang
