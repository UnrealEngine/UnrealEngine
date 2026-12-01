// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/FilterQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Toolchain/Toolchain.h"

// 1 - initial version
// 2 - outputs FParsedSnippet: forwards the parse glitches, adds its own, and does not filter a snippet with errors
// 3 - forwards to the parse output when the snippet has errors
static const FQueryRegistration GFilterSnippetQueryRegistration(&FilterSnippetQuery, "FilterSnippetQuery", 3);

void FilterSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, TQueryHandle<FParsedSnippet> Parsed, FVstFilterSettings Settings)
{
	const FParsedSnippet* ParsedSnippet = Parsed.Get();
	if (ParsedSnippet == nullptr)
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	// As CToolchain::ParseSnippet, the filter does not run on a snippet that has errors.
	if (ParsedSnippet->HasErrors())
	{
		OutHandle.FinalizeForward(Parsed);
		return;
	}

	// The parsed snippet belongs to its handle, so the output is a copy.
	const Verse::Vst::TNodeRef<Verse::Vst::Snippet> Snippet = ParsedSnippet->Vst._Root->CloneNode().As<Verse::Vst::Snippet>();

	FParsedSnippet Filtered;
	Filtered.Glitches = ParsedSnippet->Glitches;

	uLang::SBuildContext BuildContext(uLang::TSRef<uLang::CDiagnostics>::New());
	BuildContext._Params._TargetVM = Settings.bTargetVerseVM ? uLang::SBuildParams::EWhichVM::VerseVM : uLang::SBuildParams::EWhichVM::BPVM;
	BuildContext._Params._bUObjectLeniency = Settings.bUObjectLeniency;
	BuildContext._Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;

	uLang::HackVerseVMFilter(Snippet, BuildContext);

	// Numbered after the filter, which changes the tree.
	Filtered.Vst = SVstSnippet(Snippet);

	for (const uLang::TSRef<uLang::SGlitch>& Glitch : BuildContext._Diagnostics->GetGlitches())
	{
		Filtered.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Filtered));
}
