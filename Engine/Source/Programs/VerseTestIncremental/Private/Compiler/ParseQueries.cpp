// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ParseQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Memory/MemoryView.h"

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Parser/ParserPass.h"

// 1 - initial version
// 2 - marks the snippet as always valid, so that the toolchain uses it without parsing again
// 3 - outputs FParsedSnippet: the Vst with the glitches the parser reported
static const FQueryRegistration GParseSnippetQueryRegistration(&ParseSnippetQuery, "ParseSnippetQuery", 3);

bool FParsedSnippet::HasErrors() const
{
	return Glitches.ContainsByPredicate([](const FGlitchRecord& Glitch)
	{
		return uLang::GetDiagnosticInfo(static_cast<uLang::EDiagnostic>(Glitch.Id)).Severity == uLang::EDiagnosticSeverity::Error;
	});
}

const Verse::Vst::Node* SVstNodeRef::Get() const
{
	if (IsNull())
	{
		return nullptr;
	}

	const FParsedSnippet* Parsed = _Snippet.Get();
	check(Parsed != nullptr);
	return Parsed->Vst._Nodes[static_cast<int32>(_Index)];
}

void ParseSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, uLang::CUTF8String Path, FParseSettings Settings)
{
	const TQueryHandleUntyped Contents = Context.ReadFile(Path);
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
	Snippet->_SnippetVersion = Verse::Vst::Snippet::AlwaysValidVersion;

	const uLang::SBuildContext BuildContext(uLang::TSRef<uLang::CDiagnostics>::New());
	const uLang::CParserPass Parser;
	Parser.ProcessSnippet(Snippet, Text, BuildContext, Settings.VerseVersion, Settings.UploadedAtFNVersion);

	FParsedSnippet Parsed;
	Parsed.Vst = SVstSnippet(Snippet);
	for (const uLang::TSRef<uLang::SGlitch>& Glitch : BuildContext._Diagnostics->GetGlitches())
	{
		Parsed.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Parsed));
}
