// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/ParseQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

// The build params that VerseLegacy::HackVerseVMFilter reads.
struct FVstFilterSettings
{
	bool bTargetVerseVM = true;
	bool bUObjectLeniency = false;
	bool bQualifyIdentifiers = false;
};
NESS_REFLECT_STRUCT(, FVstFilterSettings, void, bTargetVerseVM, bUObjectLeniency, bQualifyIdentifiers);

// A copy of the parsed snippet with the VM filter applied, and the glitches of both. Empty if Parsed is empty.
// If Parsed has errors the filter does not run, and the output is a copy of Parsed.
// Only for packages whose scope is not PublicUser; the caller decides.
void FilterSnippetQuery(IQueryContext& Context, TOutputHandle<FParsedSnippet> OutHandle, TQueryHandle<FParsedSnippet> Parsed, FVstFilterSettings Settings);
