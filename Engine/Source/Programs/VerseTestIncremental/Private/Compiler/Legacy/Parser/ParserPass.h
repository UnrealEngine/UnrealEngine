// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/CompilerPasses/IParserPass.h"

#define UE_API 

namespace VerseLegacy
{
class CParserPass : public IParserPass
{
public:
	//~ Begin IParserPass interface
	UE_API virtual void
	ProcessSnippet(const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>& OutVst,
		const CUTF8StringView& TextViewSnippet,
		const SBuildContext& BuildContext, const uint32_t VerseVersion,
		const uint32_t UploadedAtFNVersion) const override;
	//~ End IParserPass interface
};

} // namespace uLang

#undef UE_API
