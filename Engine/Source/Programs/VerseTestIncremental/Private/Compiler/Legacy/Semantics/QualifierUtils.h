// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

namespace VerseLegacy
{
  TArray<VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Node>> QualifyAllAnalyzedIdentifiers(bool bVerbose, const TSRef<CSemanticProgram>& Program, VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Node>& Root);
}
