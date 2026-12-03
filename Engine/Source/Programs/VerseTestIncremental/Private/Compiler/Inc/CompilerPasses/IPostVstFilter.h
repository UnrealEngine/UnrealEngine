// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"

namespace VerseInc
{

class IPostVstFilter : public TModularFeature<IPostVstFilter>
{
    ULANG_FEATURE_ID_DECL(IPostVstFilter);

public:
    AUTORTFM_DISABLE virtual void Filter(const VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet>& VstSnippet, const SBuildContext& BuildContext) = 0;
};

}
