// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"

#include "HAL/Platform.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Diagnostics/Glitch.h"

// A uLang::SGlitch in a form that can be saved. The Vst node the glitch was raised on is not kept.
struct FGlitchRecord
{
	// A uLang::EDiagnostic
	uint16 Id = 0;

	uLang::CUTF8String Message;
	uLang::CUTF8String SnippetPath;

	// A uLang::STextRange
	uint32 BeginRow = 0;
	uint32 BeginColumn = 0;
	uint32 EndRow = 0;
	uint32 EndColumn = 0;
};
NESS_REFLECT_STRUCT(, FGlitchRecord, void, Id, Message, SnippetPath, BeginRow, BeginColumn, EndRow, EndColumn);

FGlitchRecord MakeGlitchRecord(const uLang::SGlitch& Glitch);

uLang::TSRef<uLang::SGlitch> MakeGlitch(const FGlitchRecord& Record);
