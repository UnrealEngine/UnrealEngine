// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/Symbol.h"
#include "Compiler/Legacy/CompilerPasses/VerseDialect.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Syntax/VstNode.h"

namespace VerseLegacy
{
    TSRef<CAstProject> DesugarVstToAst(const VerseLegacy::Verse::Vst::Project& VstProject, CSymbolTable& Symbols, CDiagnostics& Diagnostics, EVerseDialect Dialect);
}
