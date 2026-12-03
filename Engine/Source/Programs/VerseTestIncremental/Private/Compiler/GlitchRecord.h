// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"

#include "HAL/Platform.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Inc/Diagnostics/Glitch.h"

// A VerseInc::SGlitch in a form that can be saved. The Vst node the glitch was raised on is not kept.
struct FGlitchRecord
{
	// A VerseInc::EDiagnostic
	uint16 Id = 0;

	uLang::CUTF8String Message;
	uLang::CUTF8String SnippetPath;

	// A uLang::STextRange
	uint32 BeginRow = 0;
	uint32 BeginColumn = 0;
	uint32 EndRow = 0;
	uint32 EndColumn = 0;
};
namespace VerseLegacy
{
	struct SGlitch;
}

NESS_REFLECT_STRUCT(, FGlitchRecord, void, Id, Message, SnippetPath, BeginRow, BeginColumn, EndRow, EndColumn);

FGlitchRecord MakeGlitchRecord(const VerseInc::SGlitch& Glitch);

FGlitchRecord MakeGlitchRecord(const VerseLegacy::SGlitch& Glitch);

uLang::TSRef<VerseInc::SGlitch> MakeGlitch(const FGlitchRecord& Record);
