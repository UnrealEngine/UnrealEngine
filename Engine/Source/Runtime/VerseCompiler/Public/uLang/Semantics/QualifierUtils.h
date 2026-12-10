// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/Semantics/Expression.h"

namespace uLang
{
  VERSECOMPILER_API TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> QualifyAllAnalyzedIdentifiers(bool bVerbose, const TSRef<CSemanticProgram>& Program, Verse::Vst::TNodeRef<Verse::Vst::Node>& Root);
}
