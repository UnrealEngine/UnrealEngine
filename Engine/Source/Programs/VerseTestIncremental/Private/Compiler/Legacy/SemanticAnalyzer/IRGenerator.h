// Copyright Epic Games, Inc. All Rights Reserved.
// uLang IR Generator Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/Symbol.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/CompilerPasses/SemanticAnalyzerPassUtils.h"

namespace VerseLegacy
{

class CSemanticProgram;
class CDiagnostics;
class CSyntaxFunction;
class CIrGeneratorImpl;

/// Stand-alone IR generator, use _AstProject to fill in _IrProject in CSemanticProgram
bool GenerateIr(const TSRef<CSemanticProgram>& Program, const TSRef<CDiagnostics>& Diagnostics, SBuildParams::EWhichVM TargetVM, EVerseDialect Dialect);

} // namespace uLang
