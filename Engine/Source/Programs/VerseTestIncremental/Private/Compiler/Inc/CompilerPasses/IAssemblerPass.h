// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"

namespace VerseInc
{

enum class ELinkerResult
{
    Link_Skipped = -1,
    Link_Success = 0,
    Link_Failure,
    Link_Skipped_ByInjection,
    Link_Skipped_ByEmptyPass
};
inline bool operator! (ELinkerResult E) { return !(int32_t)E; }


class AUTORTFM_DISABLE IAssemblerPass : public TModularFeature<IAssemblerPass>
{
    ULANG_FEATURE_ID_DECL(IAssemblerPass);

public:
    virtual void TranslateExpressions(const TSRef<CSemanticProgram>& SemanticResult, const SBuildContext& BuildContext, const SProgramContext& ProgramContext) const = 0;
    virtual ELinkerResult Link(const SBuildContext& BuildContext, const SProgramContext& ProgramContext) const = 0;
};

}
