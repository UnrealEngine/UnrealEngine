// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

namespace VerseLegacy
{
  TArray<VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Node>> QualifyAllAnalyzedIdentifiers(bool bVerbose, const TSRef<CSemanticProgram>& Program, VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Node>& Root);

  TArray<const CExpressionBase*> FindUnresolvedIdentifiers(const TSRef<CSemanticProgram>& /*Program*/,
                                                           const CAstNode& RootNode);

  bool VerifyAllQualified(const TSRef<CSemanticProgram>& Program);

  TArray<const CExpressionBase*> FindResolvedIdentifiersWithoutDefinitions(const TSRef<CSemanticProgram>&,
                                                                           const CAstNode& RootNode);
}
