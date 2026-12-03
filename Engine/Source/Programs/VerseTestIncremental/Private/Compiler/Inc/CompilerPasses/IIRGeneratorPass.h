// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"

namespace VerseInc
{

class IIrGeneratorPass : public TModularFeature<IIrGeneratorPass>
{
    ULANG_FEATURE_ID_DECL(IIrGeneratorPass);

public:
    virtual void Initialize(const SBuildContext& BuildContext, const SProgramContext& ProgramContext) = 0;
    virtual void CleanUp(void) = 0;
    virtual void ProcessAst() const = 0;
};

}
