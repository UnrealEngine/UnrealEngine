// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParseQueries.h"

#include "QueryRegistry.h"

#include "Memory/MemoryView.h"

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Parser/ParserPass.h"

static const FQueryRegistration GParseSnippetQueryRegistration(&ParseSnippetQuery, "ParseSnippetQuery", 1);

void ParseSnippetQuery(ICompileContext& Context, TOutputHandle<Verse::Vst::TNodePtr<Verse::Vst::Snippet>> OutHandle, uLang::CUTF8String Path, FParseSettings Settings)
{
	const TCompileHandleUntyped Contents = Context.ReadFile(Path);
	if (Contents.IsEmpty())
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	// The encoding rules of uLang::CSourceFileSnippet::GetText
	const FMemoryView Bytes = Contents.GetBytes();
	const uint8* Data = static_cast<const uint8*>(Bytes.GetData());
	uint64 Size = Bytes.GetSize();

	if (Size >= 2 && (Size & 1) == 0 && ((Data[0] == 0xff && Data[1] == 0xfe) || (Data[0] == 0xfe && Data[1] == 0xff)))
	{
		// UTF-16
		OutHandle.FinalizeEmpty();
		return;
	}

	if (Size >= 3 && Data[0] == 0xef && Data[1] == 0xbb && Data[2] == 0xbf)
	{
		// UTF-8 byte order mark
		Data += 3;
		Size -= 3;
	}

	// Copied because the parser needs a terminator after the text
	const uLang::CUTF8String Text(uLang::CUTF8StringView(reinterpret_cast<const char*>(Data), static_cast<size_t>(Size)));

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet> Snippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New(Path);

	const uLang::SBuildContext BuildContext;
	const uLang::CParserPass Parser;
	Parser.ProcessSnippet(Snippet, Text, BuildContext, Settings.VerseVersion, Settings.UploadedAtFNVersion);

	*OutHandle.Allocate() = Snippet;
}
