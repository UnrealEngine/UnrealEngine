// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Toolchain/ModularFeature.h"

namespace uLang
{

class CExpressionBase;

class AUTORTFM_DISABLE IPostSemanticAnalysisFilter : public TModularFeature<IPostSemanticAnalysisFilter>
{
    ULANG_FEATURE_ID_DECL(IPostSemanticAnalysisFilter);

public:
    virtual void FilterAst(const TSRef<CSemanticProgram>& SemanticResult, const Verse::Vst::TNodeRef<Verse::Vst::Project>& VstProject, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
};

}
