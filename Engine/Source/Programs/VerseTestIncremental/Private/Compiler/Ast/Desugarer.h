// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "uLang/Common/Containers/SharedPointer.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Ast/Expression.h"
#include "Compiler/Legacy/Syntax/VstNode.h"

namespace VerseInc
{
    // The Ast of the snippet Vst, which has a root. The Ast's nodes refer to the Vst's through VstHandle.
    // Names are added to NameList and refer to it through NameListHandle, which the caller finalizes with NameList.
    // The versions are those of the snippet's package.
    uLang::TSRef<CExprSnippet> DesugarSnippet(const SVstSnippet& Vst, TQueryHandle<FParsedSnippet> VstHandle, CAstNameList& NameList, TQueryHandle<CAstNameList> NameListHandle, VerseLegacy::CDiagnostics& Diagnostics, uint32_t EffectiveVerseVersion, uint32_t UploadedAtFNVersion);
}
