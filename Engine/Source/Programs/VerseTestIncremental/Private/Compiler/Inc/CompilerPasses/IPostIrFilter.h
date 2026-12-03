// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"

namespace VerseInc
{
class CExpressionBase;

class IPostIrFilter : public TModularFeature<IPostIrFilter>
{
    ULANG_FEATURE_ID_DECL(IPostIrFilter);

public:
    AUTORTFM_DISABLE virtual void FilterIr(const TSRef<CSemanticProgram>& IrResult, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
};

}
