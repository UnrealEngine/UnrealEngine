// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/GlitchQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/DataDefinitionQueries.h"
#include "Compiler/DeclarationQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/TextRange.h"
#include "Compiler/Legacy/Syntax/VstNode.h"

// 1 - initial version
static constexpr uint32 GSnippetGlitchesQueryVersion = 1;

static void RegisterGlitchQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&SnippetGlitchesQuery, "SnippetGlitchesQuery")
		.SetVersion(GSnippetGlitchesQueryVersion);
}
static const FQueryRegistrar GGlitchQueriesRegistrar(&RegisterGlitchQueries);

void ReportGlitch(FGlitchList& List, const VerseInc::CExpressionBase& Node, VerseLegacy::EDiagnostic Id, uLang::CUTF8String Message)
{
	FGlitch& Glitch = List.Glitches.AddDefaulted_GetRef();
	Glitch.Id = static_cast<uint16>(Id);
	Glitch.Message = MoveTemp(Message);
	Glitch.Node = Node.GetMappedVstNode();
}

// The glitch with the place of its node in the text, as SGlitchLocus of the legacy compiler. Opens the node's Vst.
static FGlitchRecord LocateGlitch(const FGlitch& Glitch)
{
	FGlitchRecord Record;
	Record.Id = Glitch.Id;
	Record.Message = Glitch.Message;
	if (const VerseLegacy::Verse::Vst::Node* VstNode = Glitch.Node.Get())
	{
		const uLang::STextRange Range = VstNode->Whence();
		Record.SnippetPath = VstNode->GetSnippetPath();
		Record.BeginRow = Range.BeginRow();
		Record.BeginColumn = Range.BeginColumn();
		Record.EndRow = Range.EndRow();
		Record.EndColumn = Range.EndColumn();
	}
	return Record;
}

void SnippetGlitchesQuery(IQueryContext& Context, TOutputHandle<FSnippetGlitches> OutHandle, TQueryHandle<FDesugaredSnippet> Snippet, TLazyQueryHandle<FModuleParts> Parent)
{
	FSnippetGlitches Result;
	Result.Glitches = Snippet.Get()->Glitches;

	const TQueryHandle<FSnippetDeclarations> Declarations = Context.Execute(SnippetDeclarationsQuery, Snippet, Parent);
	for (const TQueryHandle<FDeclaration>& Declaration : Declarations.Get()->Declarations)
	{
		// TODO: every other kind of definition, and the type and access level of a data definition
		if (Declaration.Get()->Kind != EDeclarationKind::Data)
		{
			continue;
		}

		const FGlitchList* List = Context.Execute(DataDefinitionValueQuery, Declaration).GetMetadataHandle<FGlitchList>().Get();
		if (List == nullptr)
		{
			continue;
		}
		for (const FGlitch& Glitch : List->Glitches)
		{
			Result.Glitches.Add(LocateGlitch(Glitch));
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}
