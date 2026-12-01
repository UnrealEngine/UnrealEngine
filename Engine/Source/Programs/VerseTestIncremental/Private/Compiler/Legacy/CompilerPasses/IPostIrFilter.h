// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Toolchain/ModularFeature.h"

namespace VerseLegacy
{
class CExpressionBase;

class IPostIrFilter : public TModularFeature<IPostIrFilter>
{
    ULANG_FEATURE_ID_DECL(IPostIrFilter);

public:
    AUTORTFM_DISABLE virtual void FilterIr(const TSRef<CSemanticProgram>& IrResult, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
};

}
