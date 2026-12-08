// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/FilterQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Toolchain/Toolchain.h"

// 1 - initial version
// 2 - outputs FParsedSnippet: forwards the parse glitches, adds its own, and does not filter a snippet with errors
// 3 - forwards to the parse output when the snippet has errors
// 4 - the Vst is saved with the ids of its nodes
static constexpr uint32 GFilterSnippetQueryVersion = 4;

static void RegisterFilterQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&FilterSnippetQuery, "FilterSnippetQuery")
		.AddVersion(GFilterSnippetQueryVersion);
}
static const FQueryRegistrar GFilterQueriesRegistrar(&RegisterFilterQueries);

void FilterSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, TQueryHandle<FParsedSnippet> Parsed, FVstFilterSettings Settings)
{
	checkf(Settings.bTargetVerseVM, TEXT("Targeting the BPVM is unsupported. The query based compiler targets the Verse VM only."));

	const FParsedSnippet* ParsedSnippet = Parsed.Get();

	// As CToolchain::ParseSnippet, the filter does not run on a snippet that has errors.
	if (ParsedSnippet->HasErrors())
	{
		OutHandle.FinalizeForward(Parsed);
		return;
	}

	// The parsed snippet belongs to its handle, so the output is a copy.
	const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet> Snippet = ParsedSnippet->Vst.Root->CloneNode().As<VerseLegacy::Verse::Vst::Snippet>();

	FParsedSnippet Filtered;
	Filtered.Glitches = ParsedSnippet->Glitches;

	VerseLegacy::SBuildContext BuildContext(uLang::TSRef<VerseLegacy::CDiagnostics>::New());
	BuildContext._Params._TargetVM = Settings.bTargetVerseVM ? VerseLegacy::SBuildParams::EWhichVM::VerseVM : VerseLegacy::SBuildParams::EWhichVM::BPVM;
	BuildContext._Params._bUObjectLeniency = Settings.bUObjectLeniency;
	BuildContext._Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;

	VerseLegacy::HackVerseVMFilter(Snippet, BuildContext);

	// Numbered after the filter, which changes the tree.
	Filtered.Vst = SVstSnippet(Snippet);

	for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : BuildContext._Diagnostics->GetGlitches())
	{
		Filtered.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Filtered));
}
