// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "AutoRTFM/Defines.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Toolchain/ModularFeature.h"

namespace VerseLegacy
{

class CExpressionBase;

class AUTORTFM_DISABLE IPostSemanticAnalysisFilter : public TModularFeature<IPostSemanticAnalysisFilter>
{
    ULANG_FEATURE_ID_DECL(IPostSemanticAnalysisFilter);

public:
    virtual void FilterAst(const TSRef<CSemanticProgram>& SemanticResult, const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Project>& VstProject, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
};

}
