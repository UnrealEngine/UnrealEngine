// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/GlitchRecord.h"
#include "Compiler/VstSerializer.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Inc/Syntax/VstNode.h"

// What the parser reads besides the text. Both come from the snippet's package.
struct FParseSettings
{
	uint32 VerseVersion = 0;
	uint32 UploadedAtFNVersion = 0;
};
NESS_REFLECT_STRUCT(, FParseSettings, void, VerseVersion, UploadedAtFNVersion);

// A snippet and what was reported while producing it. After a failed read or parse Vst is a snippet with no children.
struct FParsedSnippet
{
	SVstSnippet Vst;
	TArray<FGlitchRecord> Glitches;

	bool HasErrors() const;
};
NESS_REFLECT_STRUCT(, FParsedSnippet, void, Vst, Glitches);

// A node of a parsed snippet. Null if _Snippet is null.
struct SVstNodeRef
{
	TQueryHandle<FParsedSnippet> _Snippet;
	uint32 _Index = 0;

	bool IsNull() const { return _Snippet.Identity.IsZero(); }

	// Opens _Snippet. Null for a null ref.
	const VerseInc::Verse::Vst::Node* Get() const;

	/** Ref to another node of this ref's snippet */
	SVstNodeRef RefTo(const VerseInc::Verse::Vst::Node* Node) const;
};

// Text, parsed as the snippet at Path. Text is raw bytes: a file's, as IQueryContext::ReadFile gives them, or any other.
// An empty handle is text that could not be read, which is an error, as is UTF-16. A handle with no bytes is empty text.
// Parser only: no toolchain injections or Vst filters run.
void ParseSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, TQueryHandleUntyped Text, uLang::CUTF8String Path, FParseSettings Settings);
