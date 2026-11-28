// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"
#include "NessCtti.h"
#include "VstSerializer.h"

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

// The file's text, parsed. Empty if the file cannot be read or is UTF-16.
// Parser only: no toolchain injections or Vst filters run. Glitches are dropped for now.
void ParseSnippetQuery(ICompileContext& Context, TOutputHandle<Verse::Vst::TNodePtr<Verse::Vst::Snippet>> OutHandle, uLang::CUTF8String Path, FParseSettings Settings);
