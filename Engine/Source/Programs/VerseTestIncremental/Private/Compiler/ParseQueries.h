// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/GlitchRecord.h"
#include "Compiler/VstSerializer.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Syntax/VstNode.h"

// What the parser reads besides the text. Both come from the snippet's package.
struct FParseSettings
{
	uint32 VerseVersion = 0;
	uint32 UploadedAtFNVersion = 0;
};
NESS_REFLECT_STRUCT(, FParseSettings, void, VerseVersion, UploadedAtFNVersion);

// A snippet and what was reported while producing it. After a failed parse Vst is a snippet with no children.
struct FParsedSnippet
{
	Verse::Vst::TNodePtr<Verse::Vst::Snippet> Vst;
	TArray<FGlitchRecord> Glitches;

	bool HasErrors() const;
};
NESS_REFLECT_STRUCT(, FParsedSnippet, void, Vst, Glitches);

// The file's text, parsed. Empty if the file cannot be read or is UTF-16.
// Parser only: no toolchain injections or Vst filters run.
void ParseSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, uLang::CUTF8String Path, FParseSettings Settings);
