// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ParseQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Memory/MemoryView.h"
#include "Templates/UnrealTemplate.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/Diagnostics/Glitch.h"
#include "Compiler/Inc/Parser/ParserPass.h"

// 1 - initial version
// 2 - marks the snippet as always valid, so that the toolchain uses it without parsing again
// 3 - outputs FParsedSnippet: the Vst with the glitches the parser reported
// 4 - a file that cannot be read is a snippet with no children and an error, not an empty output
// 5 - takes the text as a handle, which the caller reads
static const FQueryRegistration GParseSnippetQueryRegistration(&ParseSnippetQuery, "ParseSnippetQuery", 5);

bool FParsedSnippet::HasErrors() const
{
	return Glitches.ContainsByPredicate([](const FGlitchRecord& Glitch)
	{
		return VerseInc::GetDiagnosticInfo(static_cast<VerseInc::EDiagnostic>(Glitch.Id)).Severity == VerseInc::EDiagnosticSeverity::Error;
	});
}

const VerseInc::Verse::Vst::Node* SVstNodeRef::Get() const
{
	if (IsNull())
	{
		return nullptr;
	}

	const FParsedSnippet* Parsed = _Snippet.Get();
	check(Parsed != nullptr);
	return Parsed->Vst._Nodes[static_cast<int32>(_Index)];
}

SVstNodeRef SVstNodeRef::RefTo(const VerseInc::Verse::Vst::Node* Node) const
{
	if (IsNull() || Node == nullptr)
	{
		return SVstNodeRef();
	}

	const FParsedSnippet* Parsed = _Snippet.Get();
	check(Parsed != nullptr);
	const int32 Index = Parsed->Vst._Nodes.IndexOfByKey(Node);
	check(Index != INDEX_NONE);

	return SVstNodeRef{_Snippet, static_cast<uint32>(Index)};
}

// As CToolchain::FillInVst reports a snippet that has no text
static void FinalizeUnreadable(TOutputHandle<FParsedSnippet> OutHandle, const uLang::CUTF8String& Path)
{
	const VerseInc::SGlitch Glitch(
		VerseInc::SGlitchResult(VerseInc::EDiagnostic::ErrSystem_CannotReadText, uLang::CUTF8String("Error getting text contents of snippet `%s`.", *Path)),
		VerseInc::SGlitchLocus());

	FParsedSnippet Parsed;
	Parsed.Vst = SVstSnippet(VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet>::New(Path));
	Parsed.Glitches.Add(MakeGlitchRecord(Glitch));
	OutHandle.Finalize(MoveTemp(Parsed));
}

void ParseSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, TQueryHandleUntyped Text, uLang::CUTF8String Path, FParseSettings Settings)
{
	if (Text.IsEmpty())
	{
		FinalizeUnreadable(OutHandle, Path);
		return;
	}

	// The encoding rules of VerseInc::CSourceFileSnippet::GetText
	const FMemoryView Bytes = Text.GetBytes();
	const uint8* Data = static_cast<const uint8*>(Bytes.GetData());
	uint64 Size = Bytes.GetSize();

	if (Size >= 2 && (Size & 1) == 0 && ((Data[0] == 0xff && Data[1] == 0xfe) || (Data[0] == 0xfe && Data[1] == 0xff)))
	{
		// UTF-16
		FinalizeUnreadable(OutHandle, Path);
		return;
	}

	if (Size >= 3 && Data[0] == 0xef && Data[1] == 0xbb && Data[2] == 0xbf)
	{
		// UTF-8 byte order mark
		Data += 3;
		Size -= 3;
	}

	// Copied because the parser needs a terminator after the text
	const uLang::CUTF8String TextString(uLang::CUTF8StringView(reinterpret_cast<const char*>(Data), static_cast<size_t>(Size)));

	const VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet> Snippet = VerseInc::Verse::Vst::TNodeRef<VerseInc::Verse::Vst::Snippet>::New(Path);
	Snippet->_SnippetVersion = VerseInc::Verse::Vst::Snippet::AlwaysValidVersion;

	const VerseInc::SBuildContext BuildContext(uLang::TSRef<VerseInc::CDiagnostics>::New());
	const VerseInc::CParserPass Parser;
	Parser.ProcessSnippet(Snippet, TextString, BuildContext, Settings.VerseVersion, Settings.UploadedAtFNVersion);

	FParsedSnippet Parsed;
	Parsed.Vst = SVstSnippet(Snippet);
	for (const uLang::TSRef<VerseInc::SGlitch>& Glitch : BuildContext._Diagnostics->GetGlitches())
	{
		Parsed.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Parsed));
}
