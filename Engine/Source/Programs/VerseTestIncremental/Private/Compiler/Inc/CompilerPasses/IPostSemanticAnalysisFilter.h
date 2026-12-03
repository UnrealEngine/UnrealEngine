// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "AutoRTFM/Defines.h"
#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"

namespace VerseInc
{

class CExpressionBase;

class AUTORTFM_DISABLE IPostSemanticAnalysisFilter : public TModularFeature<IPostSemanticAnalysisFilter>
{
    ULANG_FEATURE_ID_DECL(IPostSemanticAnalysisFilter);

public:
    virtual void FilterAst(const TSRef<CSemanticProgram>& SemanticResult, const VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Project>& VstProject, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
};

}
