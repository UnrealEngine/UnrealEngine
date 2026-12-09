// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Toolchain/ModularFeature.h"

namespace uLang
{

class IPostVstFilter : public TModularFeature<IPostVstFilter>
{
    ULANG_FEATURE_ID_DECL(IPostVstFilter);

public:
    AUTORTFM_DISABLE virtual void Filter(Verse::Vst::TNodeRef<Verse::Vst::Snippet>& InOutSnippet, const SBuildContext& BuildContext) = 0;
};

}
