// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/Ast/AstName.h"
#include "Compiler/AstSerializer.h"
#include "Compiler/GlitchRecord.h"
#include "Compiler/ParseQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

// A snippet's Ast and what was reported while producing it. Ast is null if the Vst has errors.
struct FDesugaredSnippet
{
	VerseInc::SAstSnippet Ast;

	// The names the Ast's nodes refer to. Null if Ast is.
	TQueryHandle<VerseInc::CAstNameList> Names;

	// Those of the Vst, then the desugarer's
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FDesugaredSnippet, void, Ast, Names, Glitches);

// The Ast of one snippet. Vst is the parse or filter output, and Settings are those of the snippet's package.
// Empty if Vst is empty. A Vst with errors is not desugared.
void DesugarSnippetQuery(IQueryContext& Context, TOutputHandle<FDesugaredSnippet> OutHandle, TQueryHandle<FParsedSnippet> Vst, FParseSettings Settings);
