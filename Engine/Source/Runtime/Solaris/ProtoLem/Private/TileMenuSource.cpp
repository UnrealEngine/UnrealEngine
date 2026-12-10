// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TileMenuSource.h"
#include "Logging/LogMacros.h"
#include "ULangUEUtils.h"
#include "uLang/LSP/LSP.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Toolchain/ProgramBuildManager.h"
#include "ISolarisIde.h"
#include "IVplIde.h"
#include "VerseAssist.h"
#include "VplTheme.h"

DEFINE_LOG_CATEGORY_STATIC(LogTileMenu, Verbose, All);

FVplTileMenuSource::FVplTileMenuSource(const TSharedRef<IVplIde>& InOwningEnv)
	: OwningEnv(InOwningEnv)
	, MenuSource("")
	, Completions()
	, Vst(Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New())
{}

void FVplTileMenuSource::RefreshUsingCachedContext(const uLang::CUTF8String& FilterText, const uLang::VerseAssist::ESearchFilters Filters)
{
	const Verse::Vst::TNodePtr<Verse::Vst::Node> VstContext = CachedContext._VstLoc.IsSet() ? CachedContext._VstLoc.GetValue() : Verse::Vst::TNodePtr<Verse::Vst::Node>();
	UpdateCachedCodeCompleteContext(VstContext, CachedContext.bInterlinePicked, CachedContext.IsEditMode);
	Refresh_Impl(FilterText, Filters);
}

void FVplTileMenuSource::Refresh(const Verse::Vst::TNodePtr<Verse::Vst::Node>& VstContext, const uLang::CUTF8String& FilterText, const uLang::VerseAssist::ESearchFilters Filters, const bool IsInterlinePicked, const bool IsEditMode, uLang::TSRef<uLang::CProgramBuildManager> BuildManager)
{
	CachedContext._SemanticProgram = BuildManager->GetProgramContext()._Program;
	UpdateCachedCodeCompleteContext(VstContext, IsInterlinePicked, IsEditMode);
	Refresh_Impl(FilterText, Filters);
}

void FVplTileMenuSource::UpdateCachedCodeCompleteContext(const Verse::Vst::TNodePtr<Verse::Vst::Node>& VstContext, const bool bInterlinePicked, const bool IsEditMode)
{
	if (VstContext.IsValid())
	{
		CachedContext._VstLoc = VstContext.AsRef();
	}
	CachedContext.bInterlinePicked = bInterlinePicked;
	CachedContext.IsEditMode = IsEditMode;
}

void FVplTileMenuSource::Refresh_Impl(const uLang::CUTF8StringView& FilterText, const uLang::VerseAssist::ESearchFilters Filters)
{
	constexpr bool bShowDebugEntries = false;
	MenuSource.Empty();

	Verse::Vst::Node* VstNode = *CachedContext._VstLoc;
	uLang::TArrayG<uLang::VerseAssist::SCompletionItem, uLang::TDefaultElementAllocator<uLang::CHeapRawAllocator>> Items;
	Items.Reserve(512);	   // TODO: (YiLiangSiew) Maybe there is a better default for this based on some actual heuristics?

	char NumParentAccesses = 0;
	const uLang::LSP::ECompletionItemKind TextTypeItem = uLang::LSP::ECompletionItemKind::Text;
	const bool bCallOnCompleteForAllParents = false;
	while (VstNode)
	{
		// OPTIMIZE: (YiLiangSiew) Honestly the filter string _and_ the filter type should be applied starting from here
		// rather than getting all the items first, then filtering them out. We'll deal with that later.
		// #Jira SOL-1812 this should be accessible from here.
		// TODO: (YiLiangSiew) Move the filter logic from later in this function to go into `OnComplete` instead.
		uLang::VerseAssist::EVstNodeEditContext ContextFlags = uLang::VerseAssist::EVstNodeEditContext::Normal;
		if (CachedContext.bInterlinePicked) {
			ContextFlags |= uLang::VerseAssist::EVstNodeEditContext::InterlinePicked;
		}
		if (CachedContext.IsEditMode) {
			ContextFlags |= uLang::VerseAssist::EVstNodeEditContext::EditMode;
		}		
		uLang::VerseAssist::OnComplete(*VstNode, *CachedContext._SemanticProgram, ContextFlags, Filters, Items);

		if (bShowDebugEntries)
		{
			Items.Add({"CallingOnCompleteOnParent", "CallingOnCompleteOnParent", "", TextTypeItem, nullptr, NumParentAccesses});
		}

		if (bCallOnCompleteForAllParents)
		{
			VstNode = VstNode->AccessParent();
			NumParentAccesses++;
		}
		else
		{
			break;
		}
	}

	if (bShowDebugEntries)
	{
		Items.Add({"EndOfList", "EndOfList", "", TextTypeItem, nullptr, ' '});
	}

	// These suggestions do not parse when dropped into a string
	if (CachedContext.bInterlinePicked && uLang::VerseAssist::IsECompletionItemKindValidForFilters(uLang::LSP::ECompletionItemKind::Text, Filters))
	{
		// Temp Menu Population of stubs
		Items.Add({"using { stub{} }", "", "", TextTypeItem, nullptr, ' '});

		Items.Add({"for (stub{} := stub{} .. stub{}):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"for (stub{} := 0 .. stub{}):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"for (x := 0 .. stub{}):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"for (y := 0 .. stub{}):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add(
			{"for (stub{Index} -> stub{Value} : stub{InMap}) \n    stub{}", "", "", TextTypeItem, nullptr, ' '});

		Items.Add({"loop:\n    stub{}\nstub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"race:\n    stub{}\nstub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"rush:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"spawn(suspend):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"spawn(queue):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"spawn(now):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"spawn:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"suspend:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"queue:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"branch:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"sync(stub{Item}:stub{InList}):\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"sync:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"break", "", "", TextTypeItem, nullptr, ' '});
		Items.Add({"defer:\n    stub{}", "", "", TextTypeItem, nullptr, ' '});

		Items.Add({"newFunction():stub{}=\n    stub{}\n", "", "", TextTypeItem, nullptr, ' '});

		Items.Add({"array{stub{}}", "", "", TextTypeItem, nullptr, ' '});

		Items.Add({ "newClass := class:\n    stub{}", "", "", TextTypeItem, nullptr, ' ' });
		Items.Add({ "newEnum := enum:\n    stub{}", "", "", TextTypeItem, nullptr, ' ' });
		Items.Add({ "stub{}:stub{} = stub{}", "", "", TextTypeItem, nullptr, ' ' });
	}

	// NOTE: (YiLiangSiew) The filter text is always the first item in the final source text.
	uLang::CUTF8StringBuilder ResultString(FilterText);
	ResultString.Append("\n");
	const char* Separator = "";

	for (const uLang::VerseAssist::SCompletionItem& Item : Items)
	{
		// TODO: (YiLiangSiew) This check might be redundant now.
		if (Item.Kind == uLang::LSP::ECompletionItemKind::Invalid)
		{
			continue;
		}
		const bool bIsFunction = Item.Kind == uLang::LSP::ECompletionItemKind::Function;
		if (FilterText.IsEmpty() || Item.SourceString.ToStringView().ContainsCaseIndependent(FilterText))
		{
			// Append \n + Name + ()
			ResultString.Append(Separator);
			ResultString.Append(Item.SourceString);
			Separator = "\n";
		}
	};
	ResultString.Append("\n");

	if (bShowDebugEntries)
	{
		ResultString.Append("\n LastLine");
	}

	MenuSource = ResultString.MoveToString();
	Completions = Items;

	bVstIsStale = true;
	OnDataUpdate_Delegate.Broadcast();
}

const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& FVplTileMenuSource::GenVst()
{
	if (bVstIsStale)
	{
		uLang::TSRef<uLang::CProgramBuildManager> BuildManager = OwningEnv->GetBuildManagerRef();
		uLang::SBuildContext ParseContext;
		Verse::Vst::TNodePtr<Verse::Vst::Snippet> ParsedVst;
		BuildManager->ParseSnippet(ParsedVst, Vst->GetPath(), MenuSource, ParseContext);
		if (ParsedVst)
		{
			Vst = ParsedVst.AsRef();
		}
		bVstIsStale = false;

		for (const uLang::TSRef<uLang::SGlitch>& Glitch : ParseContext._Diagnostics->GetGlitches())
		{
			switch (Glitch->_Result.GetInfo().Severity)
			{
			case uLang::EDiagnosticSeverity::Info:
				UE_LOGF(LogTileMenu, Display, "Parse Log vErr%d (%d, %d): %ls", (int32)Glitch->_Result._Id, Glitch->_Locus._Range.EndRow(), Glitch->_Locus._Range.EndColumn(), *FULangConversionUtils::ULangStrToFString(Glitch->_Result._Message));
				break;
			case uLang::EDiagnosticSeverity::Warning:
				UE_LOGF(LogTileMenu, Warning, "Parse Warning vErr%d (%d, %d): %ls", (int32)Glitch->_Result._Id, Glitch->_Locus._Range.EndRow(), Glitch->_Locus._Range.EndColumn(), *FULangConversionUtils::ULangStrToFString(Glitch->_Result._Message));
				break;
			case uLang::EDiagnosticSeverity::Error:
				UE_LOGF(LogTileMenu, Error, "Parse Error vErr%d (%d, %d): %ls", (int32)Glitch->_Result._Id, Glitch->_Locus._Range.EndRow(), Glitch->_Locus._Range.EndColumn(), *FULangConversionUtils::ULangStrToFString(Glitch->_Result._Message));
				break;
			default:
				break;
			};
		}
	}
	return Vst;
}

void FVplTileMenuSource::OnVstMutated(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVst)
{
	ensureAlwaysMsgf(false, TEXT("Nothing should be mutating the menu model."));
	Vst = NewVst;
	bVstIsStale = true;
}
