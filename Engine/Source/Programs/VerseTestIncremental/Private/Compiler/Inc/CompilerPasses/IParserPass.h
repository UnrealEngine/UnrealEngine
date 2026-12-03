// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Toolchain/ModularFeature.h"
#include "Compiler/Inc/Syntax/VstNode.h" // for Vst::Node
#include "uLang/Common/Containers/Array.h"

namespace VerseInc
{

class IParserPass : public TModularFeature<IParserPass>
{
    ULANG_FEATURE_ID_DECL(IParserPass);

public:
    virtual void ProcessSnippet(const VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet>& OutVst, const CUTF8StringView& TextViewSnippet, const SBuildContext& BuildContext, const uint32_t VerseVersion, const uint32_t UploadedAtFNVersion) const = 0;
};

}
