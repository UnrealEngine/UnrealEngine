// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ParseQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Memory/MemoryView.h"
#include "Templates/UnrealTemplate.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Diagnostics/Glitch.h"
#include "Compiler/Legacy/Parser/ParserPass.h"

// 1 - initial version
// 2 - marks the snippet as always valid, so that the toolchain uses it without parsing again
// 3 - outputs FParsedSnippet: the Vst with the glitches the parser reported
// 4 - a file that cannot be read is a snippet with no children and an error, not an empty output
// 5 - takes the text as a handle, which the caller reads
// 6 - the Vst is saved with the ids of its nodes
static constexpr uint32 GParseSnippetQueryVersion = 6;

static void RegisterParseQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&ParseSnippetQuery, "ParseSnippetQuery")
		.AddVersion(GParseSnippetQueryVersion);
}
static const FQueryRegistrar GParseQueriesRegistrar(&RegisterParseQueries);

bool FParsedSnippet::HasErrors() const
{
	return Glitches.ContainsByPredicate([](const FGlitchRecord& Glitch)
	{
		return VerseLegacy::GetDiagnosticInfo(static_cast<VerseLegacy::EDiagnostic>(Glitch.Id)).Severity == VerseLegacy::EDiagnosticSeverity::Error;
	});
}

const VerseLegacy::Verse::Vst::Node* SVstNodeRef::Get() const
{
	if (Snippet.IsNullOrEmpty())
	{
		return nullptr;
	}
	const VerseLegacy::Verse::Vst::Node* Node = Snippet.Get()->Vst.FindNode(Id);
	checkf(Node != nullptr, TEXT("A Vst node ref names a node its snippet does not have."));
	return Node;
}

// As CToolchain::FillInVst reports a snippet that has no text
static void FinalizeUnreadable(TOutputHandle<FParsedSnippet> OutHandle, const uLang::CUTF8String& Path)
{
	const VerseLegacy::SGlitch Glitch(
		VerseLegacy::SGlitchResult(VerseLegacy::EDiagnostic::ErrSystem_CannotReadText, uLang::CUTF8String("Error getting text contents of snippet `%s`.", *Path)),
		VerseLegacy::SGlitchLocus());

	FParsedSnippet Parsed;
	Parsed.Vst = SVstSnippet(VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>::New(Path));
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

	// The encoding rules of VerseLegacy::CSourceFileSnippet::GetText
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

	const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet> Snippet = VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>::New(Path);
	Snippet->_SnippetVersion = VerseLegacy::Verse::Vst::Snippet::AlwaysValidVersion;

	const VerseLegacy::SBuildContext BuildContext(uLang::TSRef<VerseLegacy::CDiagnostics>::New());
	const VerseLegacy::CParserPass Parser;
	Parser.ProcessSnippet(Snippet, TextString, BuildContext, Settings.VerseVersion, Settings.UploadedAtFNVersion);

	FParsedSnippet Parsed;
	Parsed.Vst = SVstSnippet(Snippet);
	for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : BuildContext._Diagnostics->GetGlitches())
	{
		Parsed.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Parsed));
}
