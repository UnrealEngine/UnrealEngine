// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/DesugarQueries.h"

#include "Compiler/Ast/Desugarer.h"
#include "QueryEngine/QueryRegistry.h"

#include "Templates/UnrealTemplate.h"

#include "Compiler/Legacy/Diagnostics/Diagnostics.h"

// 1 - initial version
static const FQueryRegistration GDesugarSnippetQueryRegistration(&DesugarSnippetQuery, "DesugarSnippetQuery", 1);

void DesugarSnippetQuery(IQueryContext& Context, TOutputHandle<FDesugaredSnippet> OutHandle, TQueryHandle<FParsedSnippet> Vst, FParseSettings Settings)
{
	const FParsedSnippet* Parsed = Vst.Get();
	if (Parsed == nullptr)
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	FDesugaredSnippet Desugared;
	Desugared.Glitches = Parsed->Glitches;

	// As CToolchain::BuildProject, nothing is compiled after a syntax error.
	if (Parsed->HasErrors())
	{
		OutHandle.Finalize(MoveTemp(Desugared));
		return;
	}

	// Made first, as the names in the Ast refer to it.
	const TOutputHandle<VerseInc::CAstNameList> NamesHandle = Context.CreateHandle<VerseInc::CAstNameList>();
	VerseInc::CAstNameList Names;

	VerseLegacy::CDiagnostics Diagnostics;
	Desugared.Ast._Root = VerseInc::DesugarSnippet(Parsed->Vst, Vst, Names, NamesHandle, Diagnostics, Settings.VerseVersion, Settings.UploadedAtFNVersion);
	Desugared.Names = NamesHandle;

	for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : Diagnostics.GetGlitches())
	{
		Desugared.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	NamesHandle.Finalize(MoveTemp(Names));
	OutHandle.Finalize(MoveTemp(Desugared));
}
