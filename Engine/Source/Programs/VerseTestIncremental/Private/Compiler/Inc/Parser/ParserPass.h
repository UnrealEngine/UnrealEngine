// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/CompilerPasses/IParserPass.h"

#define UE_API 

namespace VerseInc
{
class CParserPass : public IParserPass
{
public:
	//~ Begin IParserPass interface
	UE_API virtual void
	ProcessSnippet(const VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet>& OutVst,
		const CUTF8StringView& TextViewSnippet,
		const SBuildContext& BuildContext, const uint32_t VerseVersion,
		const uint32_t UploadedAtFNVersion) const override;
	//~ End IParserPass interface
};

} // namespace uLang

#undef UE_API
