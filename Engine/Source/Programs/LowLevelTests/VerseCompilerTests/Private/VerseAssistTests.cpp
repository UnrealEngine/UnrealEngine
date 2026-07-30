// Copyright Epic Games, Inc. All Rights Reserved.

#include <VerseAssist.h>
#include <VerseAssistStrings.h>
#include <uLang/Common/Common.h>
#include <uLang/Common/Text/FilePathUtils.h>

#include "uLang/HostServices/FileSystem.h"
#include "uLang/HostServices/ProcessUtils.h"
#include <uLang/Parser/ParserPass.h>
#include <uLang/SemanticAnalyzer/IRGeneratorPass.h>
#include <uLang/SemanticAnalyzer/SemanticAnalyzerPass.h>
#include <uLang/Semantics/TypeAlias.h>
#include <uLang/SourceProject/SourceFileProject.h>
#include <uLang/SourceProject/SourceProject.h>
#include <uLang/Syntax/VstNode.h>
#include <uLang/Syntax/vsyntax_types.h>
#include "uLang/Toolchain/AvailableAttributeVstFilter.h"
#include <uLang/Toolchain/ModularFeatureManager.h>
#include <uLang/Toolchain/ProgramBuildManager.h>

#include "Modules/ModuleManager.h"

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include "CompilerTestsCommon.h"

namespace VerseAssistTests
{

using uLang::TArray;
using uLang::VerseAssist::AreSCompletionItemsEqual;
using uLang::VerseAssist::ESearchFilters;
using uLang::VerseAssist::EVstNodeEditContext;
using uLang::VerseAssist::OnComplete;
using uLang::VerseAssist::SCompletionItem;

bool AreDuplicateCompletionCandidatesPresent(const TArray<SCompletionItem>& Completions)
{
	// TODO: (YiLiangSiew) No hashmap in uLang, it seems?
	TArray<SCompletionItem> VisitedMap;
	for (const SCompletionItem& Completion : Completions)
	{
		for (const SCompletionItem& c : VisitedMap)
		{
			if (AreSCompletionItemsEqual(c, Completion))
			{
				return true;
			}
		}
		VisitedMap.Add(Completion);
	}

	return false;
}

int32_t FindSCompletionItem(const SCompletionItem& SearchItem, const TArray<SCompletionItem>& ItemsToSearch)
{
	for (int32_t i = 0; i < ItemsToSearch.Num(); ++i)
	{
		const SCompletionItem& Item = ItemsToSearch[i];
		if (AreSCompletionItemsEqual(Item, SearchItem))
		{
			return i;
		}
	}
	return -1;
}

bool AreCompletionCandidateResultsEquivalent(const TArray<SCompletionItem>& A, const TArray<SCompletionItem>& B)
{
	// TODO: (YiLiangSiew) No hashmap, so we're just doing it with an array for now.
	if (A.Num() != B.Num())
	{
		return false;
	}
	TArray<SCompletionItem> VisitedItems(A);

	for (const SCompletionItem& Item : B)
	{
		const int32_t Idx = FindSCompletionItem(Item, VisitedItems);
		if (Idx != -1)
		{
			VisitedItems.RemoveAt(Idx);
		}
	}

	if (VisitedItems.Num() == 0)
	{
		return true;
	}
	else
	{
		return false;
	}
}

struct BuildVerseScriptResult
{
	uLang::TSPtr<uLang::CProgramBuildManager> ProgramBuildManager;
	uLang::TSPtr<uLang::CSourceFileProject> SourceFileProject;
	uLang::TSPtr<uLang::CSemanticProgram> SemanticProgram;
	Verse::Vst::TNodePtr<Verse::Vst::Snippet> Vst;
	uLang::SBuildResults BuildResults;
};

bool BuildVerseScriptAndFindVstRoot(
	const uLang::CUTF8String& PathToVerseProject, const uLang::CUTF8String& SnippetPath, const uLang::CUTF8String& PackageName, const uLang::CUTF8String& ModuleName, BuildVerseScriptResult& OutResult, const bool bPrintErrorsToStdout)
{
	const uLang::TSRef<uLang::CFileSystem> FileSystem = uLang::TSRef<uLang::CFileSystem>::New();
	uLang::CUTF8StringBuilder VerseTestScriptContents;
	const bool bReadSuccess = FileSystem->FileRead(SnippetPath.AsCString(), [&VerseTestScriptContents](size_t ByteSize) { return (void*) VerseTestScriptContents.AppendBuffer(ByteSize); });

	if (!bReadSuccess)
	{
		return false;
	}

	uLang::SBuildContext BuildContext;
	BuildContext._Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	if (bPrintErrorsToStdout)
	{
		BuildContext._Diagnostics->OnGlitchEvent().Subscribe([](const uLang::TSRef<uLang::SGlitch>& Glitch) { printf("%s\n", Glitch->AsFormattedString().AsCString()); });
	}

	const uLang::TSPtr<uLang::CSourceFileProject> SourceFileProject = uLang::TSRef<uLang::CSourceFileProject>::New(PathToVerseProject, FileSystem, BuildContext._Diagnostics);

	if (BuildContext._Diagnostics->HasErrors())
	{
		return false;
	}

	const uLang::TSRef<uLang::CSymbolTable> SharedSymbolTable = uLang::TSRef<uLang::CSymbolTable>::New();
	const uLang::TSRef<uLang::CSemanticProgram> SemanticProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
	SemanticProgram->Initialize(SharedSymbolTable);
	SemanticProgram->PopulateCoreAPI();
	uLang::SBuildManagerParams BuildManagerParams;
	BuildManagerParams._ExistingProgram = SemanticProgram;
	const uLang::TSRef<uLang::CProgramBuildManager> ProgramBuildManager = uLang::TSRef<uLang::CProgramBuildManager>::New(BuildManagerParams);
	ProgramBuildManager->SetSourceProject(SourceFileProject.AsRef());
	const uLang::SBuildResults BuildResults = ProgramBuildManager->BuildProject(*SourceFileProject.Get(), BuildContext);
	const uLang::CSourceProject::SPackage* Package = SourceFileProject->FindPackage(PackageName, "/localhost");
	if (Package == nullptr)
	{
		return false;
	}

	const uLang::TOptional<uLang::TSRef<uLang::CSourceModule>> Module = Package->_Package->_RootModule->FindSubmodule(ModuleName);
	const uLang::TSRefArray<uLang::ISourceSnippet> ModuleSnippets = (*Module)->_SourceSnippets;
	const uLang::TSRef<uLang::ISourceSnippet> Snippet = ModuleSnippets[0];
	const Verse::Vst::TNodeRef<Verse::Vst::Snippet> Vst = *(Snippet->GetVst());

	OutResult.ProgramBuildManager = ProgramBuildManager;
	OutResult.SourceFileProject = SourceFileProject;
	OutResult.SemanticProgram = SemanticProgram;
	OutResult.Vst = Vst;
	OutResult.BuildResults = BuildResults;

	return true;
}

TEST_CASE_METHOD(CAssistBaseTest, "Testing VerseAssist on placeholders", "[VerseAssist]")
{
	const uLang::CUTF8String PlaceholdersVerseScriptPath = GetResourcePath("placeholders", "placeholders.verse");

	const uLang::CUTF8String PathToVerseProject = GetResourcePath("placeholders", "placeholders.vproject");

	BuildVerseScriptResult BuildResult;
	const bool bBuilt = BuildVerseScriptAndFindVstRoot(PathToVerseProject, PlaceholdersVerseScriptPath, "placeholders", "placeholders", BuildResult, false);

	REQUIRE(bBuilt == true);
	// NOTE: (YiLiangSiew) We expect placeholders in the code to generate glitches.
	REQUIRE(BuildResult.BuildResults.HasFailure() == true);
	REQUIRE(BuildResult.Vst.IsValid() == true);
	REQUIRE(BuildResult.Vst->GetChildCount() > 0);
	REQUIRE(BuildResult.Vst->GetChildCount() >= 9);

	uLang::TSRef<uLang::CProgramBuildManager> ProgramBuildManager = BuildResult.ProgramBuildManager.AsRef();
	uLang::TSRef<uLang::CSourceFileProject> SourceFileProject = BuildResult.SourceFileProject.AsRef();
	uLang::TSRef<uLang::CSemanticProgram> SemanticProgram = BuildResult.SemanticProgram.AsRef();
	Verse::Vst::TNodeRef<Verse::Vst::Snippet> Vst = BuildResult.Vst.AsRef();

	// NOTE: (YiLiangSiew) Now actually test VerseAssist!
	TArray<SCompletionItem> OutItems;

	const uLang::CModule* localhostModule = SemanticProgram->FindFirstDefinitionOfKind<uLang::CModule>(SemanticProgram->GetSymbols()->AddChecked("localhost"));
	REQUIRE(localhostModule);
	const uLang::CModule* placeholdersModule = localhostModule->FindFirstDefinitionOfKind<uLang::CModule>(SemanticProgram->GetSymbols()->AddChecked("placeholders"));
	REQUIRE(placeholdersModule);
	const uLang::CClass* vec2Class = placeholdersModule->FindFirstDefinitionOfKind<uLang::CClass>(SemanticProgram->GetSymbols()->AddChecked("vec2"));
	REQUIRE(vec2Class);

	SECTION("Placeholders on snippet-level interlines should return the same completions as a normal interline completion would")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[3];

		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());

		TArray<SCompletionItem> CompletionsForInterlineVstNode;
		const int NumCompletionsForInterlineVstNode = OnComplete(*DefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, CompletionsForInterlineVstNode);

		CHECK(NumCompletionsForInterlineVstNode > 0);

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& PlaceholderVstNode = Vst->GetChildren()[5];

		REQUIRE(PlaceholderVstNode->IsA<Verse::Vst::Placeholder>());

		TArray<SCompletionItem> CompletionsForPlaceholderVstNode;
		const int NumCompletionsForPlaceholderVstNode = OnComplete(*PlaceholderVstNode, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, CompletionsForPlaceholderVstNode);

		CHECK(NumCompletionsForPlaceholderVstNode > 0);
		CHECK(AreCompletionCandidateResultsEquivalent(CompletionsForInterlineVstNode, CompletionsForPlaceholderVstNode));
	}

	SECTION("Placeholders in class definitions should return the same completions as a normal interline completion would")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[6];

		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ClauseVstNode = DefinitionVstNode->GetChildren()[1];

		REQUIRE(ClauseVstNode->IsA<Verse::Vst::Clause>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& MacroVstNode = ClauseVstNode->GetChildren()[0];

		REQUIRE(MacroVstNode->IsA<Verse::Vst::Macro>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& InnerClauseVstNode = MacroVstNode->GetChildren()[1];

		REQUIRE(InnerClauseVstNode->IsA<Verse::Vst::Clause>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& InnerDefinitionVstNode = InnerClauseVstNode->GetChildren()[0];

		REQUIRE(InnerDefinitionVstNode->IsA<Verse::Vst::Definition>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& PlaceholderVstNode = InnerClauseVstNode->GetChildren()[1];

		REQUIRE(PlaceholderVstNode->IsA<Verse::Vst::Placeholder>());

		TArray<SCompletionItem> CompletionsForInterlineVstNode;
		const int NumCompletionsForInterlineVstNode = OnComplete(*InnerDefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, CompletionsForInterlineVstNode);

		CHECK(NumCompletionsForInterlineVstNode > 0);

		TArray<SCompletionItem> CompletionsForPlaceholderVstNode;
		const int NumCompletionsForPlaceholderVstNode = OnComplete(*PlaceholderVstNode, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, CompletionsForPlaceholderVstNode);

		CHECK(NumCompletionsForPlaceholderVstNode > 0);
		CHECK(AreCompletionCandidateResultsEquivalent(CompletionsForInterlineVstNode, CompletionsForPlaceholderVstNode));
	}

	SECTION("Placeholders in array stubs should show completions")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[12];

		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ClauseVstNode = DefinitionVstNode->GetChildren()[1];

		REQUIRE(ClauseVstNode->IsA<Verse::Vst::Clause>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& MacroVstNode = ClauseVstNode->GetChildren()[0];

		REQUIRE(MacroVstNode->IsA<Verse::Vst::Macro>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& InnerClauseVstNode = MacroVstNode->GetChildren()[1];

		REQUIRE(InnerClauseVstNode->IsA<Verse::Vst::Clause>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& PlaceholderVstNode = InnerClauseVstNode->GetChildren()[0];

		REQUIRE(PlaceholderVstNode->IsA<Verse::Vst::Placeholder>());

		TArray<SCompletionItem> CompletionsForPlaceholderVstNode;
		const int NumCompletionsForPlaceholderVstNode = OnComplete(*PlaceholderVstNode, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, CompletionsForPlaceholderVstNode);

		CHECK(NumCompletionsForPlaceholderVstNode > 0);

		// TODO: (YiLiangSiew) When filtered array completions are available by type, test for them here.
	}

	SECTION("Placeholders for function return types should give correct completion candidates")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[14];

		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& TypeSpecVstNode = DefinitionVstNode->GetChildren()[0];

		REQUIRE(TypeSpecVstNode->IsA<Verse::Vst::TypeSpec>());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& PlaceholderVstNode = TypeSpecVstNode->GetChildren()[1];

		REQUIRE(PlaceholderVstNode->IsA<Verse::Vst::Placeholder>());

		TArray<SCompletionItem> CompletionsForPlaceholderVstNode;
		const int NumCompletionsForPlaceholderVstNode = OnComplete(*PlaceholderVstNode, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, CompletionsForPlaceholderVstNode);

		CHECK(NumCompletionsForPlaceholderVstNode > 0);

		const SCompletionItem Vec2Candidate = {"vec2", "", "", uLang::LSP::ECompletionItemKind::Class, vec2Class, '\0'};
		const int32_t CandidateIndex = FindSCompletionItem(Vec2Candidate, CompletionsForPlaceholderVstNode);

		CHECK(CandidateIndex != -1);
	}
}

TEST_CASE_METHOD(CAssistBaseTest, "Testing VerseAssist on a minimal Verse example", "[VerseAssist]")
{
	// NOTE: (YiLiangSiew) Setup to compile and parse our minimal snippet and run the semantic analyzer on it to get a VST tree

	const uLang::CUTF8String MinimalVerseScriptPath = GetResourcePath("minimal", "minimal.verse");
	const uLang::CUTF8String PathToVerseProject = GetResourcePath("minimal", "minimal.vproject");

	BuildVerseScriptResult BuildResult;
	const bool bBuilt = BuildVerseScriptAndFindVstRoot(PathToVerseProject, MinimalVerseScriptPath, "minimal", "minimal", BuildResult, true);

	REQUIRE(bBuilt == true);
	REQUIRE(BuildResult.BuildResults.HasFailure() == false);
	REQUIRE(BuildResult.Vst.IsValid() == true);
	REQUIRE(BuildResult.Vst->GetChildCount() > 0);
	REQUIRE(BuildResult.Vst->GetChildCount() >= 9);

	uLang::TSRef<uLang::CProgramBuildManager> ProgramBuildManager = BuildResult.ProgramBuildManager.AsRef();
	uLang::TSRef<uLang::CSourceFileProject> SourceFileProject = BuildResult.SourceFileProject.AsRef();
	uLang::TSRef<uLang::CSemanticProgram> SemanticProgram = BuildResult.SemanticProgram.AsRef();
	Verse::Vst::TNodeRef<Verse::Vst::Snippet> Vst = BuildResult.Vst.AsRef();

	// NOTE: (YiLiangSiew) Now actually test VerseAssist!
	TArray<SCompletionItem> OutItems;

	SECTION("Snippets should return all candidates that are available")
	{
		const int NumCompletionsForSnippetVstNode = OnComplete(*BuildResult.Vst, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, OutItems);
		CHECK(NumCompletionsForSnippetVstNode >= 11);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);
	}

	SECTION("Functions should return completions filtered by their return type")
	{
		// NOTE: (YiLiangSiew) Test that a function which returns `void` should have no completion candidates.
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ProcDefinitionVstNode = Vst->GetChildren()[7];

		REQUIRE(ProcDefinitionVstNode.IsValid() == true);
		REQUIRE(ProcDefinitionVstNode->GetElementType() == Verse::Vst::NodeType::Definition);
		REQUIRE(ProcDefinitionVstNode->GetChildCount() == ProcDefinitionVstNode->NumRequiredChildren());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ProcClauseVstNode = ProcDefinitionVstNode->GetChildren()[1];

		REQUIRE(ProcClauseVstNode.IsValid() == true);
		REQUIRE(ProcClauseVstNode->GetElementType() == Verse::Vst::NodeType::Clause);
		REQUIRE(ProcClauseVstNode->GetChildCount() == 1);

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ProcControlVstNode = ProcClauseVstNode->GetChildren()[0];

		REQUIRE(ProcControlVstNode.IsValid() == true);
		REQUIRE(ProcControlVstNode->GetElementType() == Verse::Vst::NodeType::Control);
		REQUIRE(ProcControlVstNode->GetChildCount() == 0);

		const int NumCompletionsForProcReturnsVoidVstNode = OnComplete(*ProcControlVstNode, *SemanticProgram, EVstNodeEditContext::Normal, ESearchFilters::All, OutItems);
		REQUIRE(NumCompletionsForProcReturnsVoidVstNode == 0);

		// NOTE: (YiLiangSiew) Test return type filtering for function that returns an integer.
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[8];

		REQUIRE(DefinitionVstNode.IsValid() == true);
		REQUIRE(DefinitionVstNode->GetElementType() == Verse::Vst::NodeType::Definition);
		REQUIRE(DefinitionVstNode->GetChildCount() == DefinitionVstNode->NumRequiredChildren());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ClauseVstNode = DefinitionVstNode->GetChildren()[1];

		REQUIRE(ClauseVstNode.IsValid() == true);
		REQUIRE(ClauseVstNode->GetElementType() == Verse::Vst::NodeType::Clause);
		REQUIRE(ClauseVstNode->GetChildCount() == 2);

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ControlVstNode = ClauseVstNode->GetChildren()[1];

		REQUIRE(ControlVstNode.IsValid() == true);
		REQUIRE(ControlVstNode->GetElementType() == Verse::Vst::NodeType::Control);
		REQUIRE(ControlVstNode->GetChildCount() == 1);

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& IntLiteralVstNode = ControlVstNode->GetChildren()[0];

		REQUIRE(IntLiteralVstNode.IsValid() == true);
		REQUIRE(IntLiteralVstNode->GetElementType() == Verse::Vst::NodeType::IntLiteral);
		REQUIRE(IntLiteralVstNode->GetChildCount() == IntLiteralVstNode->NumRequiredChildren());

		const int NumCompletionsForProcReturnsIntVstNode = OnComplete(*IntLiteralVstNode, *SemanticProgram, EVstNodeEditContext::EditMode, ESearchFilters::All, OutItems);
		// TODO: (YiLiangSiew) assert more accurately against the actual items instead of the number of items.
		CHECK(NumCompletionsForProcReturnsIntVstNode > 0);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		// TODO: (YiLiangSiew) Expand on tests for various filters in more cases.
	}

	SECTION("Interline selections should return completions for anything that is available")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[1];

		REQUIRE(DefinitionVstNode.IsValid() == true);
		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());

		const int NumCompletionsForInterline1 = OnComplete(*DefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, OutItems);

		CHECK(NumCompletionsForInterline1 > 0);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		TArray<SCompletionItem> AnotherCompletionItems;
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& AnotherDefinitionVstNode = Vst->GetChildren()[4];
		const int NumCompletionsForInterline4 = OnComplete(*AnotherDefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, AnotherCompletionItems);

		// TODO: (YiLiangSiew) Should check both arrays are identical
		CHECK(NumCompletionsForInterline4 > 0);
		CHECK(AreDuplicateCompletionCandidatesPresent(AnotherCompletionItems) == false);
		CHECK(NumCompletionsForInterline1 == NumCompletionsForInterline4);
	}

	SECTION("The `if` completion shouldn't show up outside of a function")
	{
		// Purposely choose a context where it shouldn't show up
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[0];

		REQUIRE(DefinitionVstNode.IsValid() == true);
		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());
		REQUIRE(DefinitionVstNode->GetChildCount() == DefinitionVstNode->NumRequiredChildren());

		OnComplete(*DefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, OutItems);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		const uLang::CUTF8String IfText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_if]);
		uLang::CUTF8StringBuilder IfStub(IfText);
		IfStub.AppendFormat(" (stub{}) \n {stub{}}");
		const SCompletionItem IfCandidate = {IfStub.MoveToString(), uLang::VerseAssistStrings::CompletionDetailTextIf, "", uLang::LSP::ECompletionItemKind::Text, SemanticProgram->GetDefaultUnknownType(), ' '};
		const int32_t IfCandidateIndex = FindSCompletionItem(IfCandidate, OutItems);

		CHECK(IfCandidateIndex == -1);

		const uLang::CUTF8String ElseText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_else]);
		uLang::CUTF8StringBuilder IfElseStub(IfText);
		IfElseStub.AppendFormat(" (stub{}) \n {stub{}} \n ");
		IfElseStub.Append(ElseText);
		IfElseStub.AppendFormat(" \n {stub{}}");
		const SCompletionItem IfElseCandidate = {IfElseStub.MoveToString(), uLang::VerseAssistStrings::CompletionDetailTextIfElse, "", uLang::LSP::ECompletionItemKind::Text, SemanticProgram->GetDefaultUnknownType(), ' '};
		const int32_t IfElseCandidateIndex = FindSCompletionItem(IfElseCandidate, OutItems);

		CHECK(IfElseCandidateIndex == -1);
	}

	SECTION("The `if` completion should show up when inside of a function")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[7];

		REQUIRE(DefinitionVstNode.IsValid() == true);
		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());
		REQUIRE(DefinitionVstNode->GetChildCount() == DefinitionVstNode->NumRequiredChildren());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ClauseVstNode = DefinitionVstNode->GetChildren()[1];

		REQUIRE(ClauseVstNode.IsValid() == true);
		REQUIRE(ClauseVstNode->IsA<Verse::Vst::Clause>());

		const int NumCompletions = OnComplete(*ClauseVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, OutItems);

		CHECK(NumCompletions > 0);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		const uLang::CUTF8String IfText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_if]);
		uLang::CUTF8StringBuilder IfStub(IfText);
		IfStub.Append(" (stub{}):\n    stub{}");
		const SCompletionItem IfCandidate = {IfStub.MoveToString(), uLang::VerseAssistStrings::CompletionDetailTextIf, "", uLang::LSP::ECompletionItemKind::Snippet, SemanticProgram->GetDefaultUnknownType(), 0};
		const int32_t IfCandidateIndex = FindSCompletionItem(IfCandidate, OutItems);

		CHECK(IfCandidateIndex != -1);

		const uLang::CUTF8String ElseText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_else]);
		uLang::CUTF8StringBuilder IfElseStub(IfText);
		IfElseStub.Append(" (stub{}):\n    stub{}\n");
		IfElseStub.Append(ElseText);
		IfElseStub.Append(":\n    stub{}");
		const SCompletionItem IfElseCandidate = {IfElseStub.MoveToString(), uLang::VerseAssistStrings::CompletionDetailTextIfElse, "", uLang::LSP::ECompletionItemKind::Snippet, SemanticProgram->GetDefaultUnknownType(), 0};
		const int32_t IfElseCandidateIndex = FindSCompletionItem(IfElseCandidate, OutItems);

		CHECK(IfElseCandidateIndex != -1);
	}

	SECTION("The `return` completion should show up when in a function.")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& DefinitionVstNode = Vst->GetChildren()[10];

		REQUIRE(DefinitionVstNode.IsValid() == true);
		REQUIRE(DefinitionVstNode->IsA<Verse::Vst::Definition>());
		REQUIRE(DefinitionVstNode->GetChildCount() == DefinitionVstNode->NumRequiredChildren());

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& ClauseVstNode = DefinitionVstNode->GetChildren()[1];

		REQUIRE(ClauseVstNode.IsValid() == true);
		REQUIRE(ClauseVstNode->IsA<Verse::Vst::Clause>());

		const int NumCompletionsForClauseInterline = OnComplete(*ClauseVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, OutItems);

		CHECK(NumCompletionsForClauseInterline > 0);
		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		const uLang::CUTF8String ReturnText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_return]);
		const SCompletionItem ReturnCandidate = {ReturnText, uLang::VerseAssistStrings::CompletionDetailTextReturn, "void", uLang::LSP::ECompletionItemKind::Keyword, &SemanticProgram->_falseType, 0};
		const int32_t ReturnCandidateIndex = FindSCompletionItem(ReturnCandidate, OutItems);
		CHECK(ReturnCandidateIndex != -1);
	}

	SECTION("The `return` completion shouldn't show up when not in a function.")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& IntDefinitionVstNode = Vst->GetChildren()[0];
		OnComplete(*IntDefinitionVstNode, *SemanticProgram, EVstNodeEditContext::InterlinePicked, ESearchFilters::All, OutItems);

		CHECK(AreDuplicateCompletionCandidatesPresent(OutItems) == false);

		const uLang::CTypeBase* ReturnResultType = uLang::CExprReturn().GetResultType(*SemanticProgram.Get());

		REQUIRE(ReturnResultType != nullptr);

		const uLang::CUTF8String ReturnText = uLang::CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_return]);
		const SCompletionItem ReturnCandidate = {ReturnText, uLang::VerseAssistStrings::CompletionDetailTextReturn, ReturnResultType->AsCode(), uLang::LSP::ECompletionItemKind::Keyword, ReturnResultType, 0};
		const int32_t FoundReturnCandidate = FindSCompletionItem(ReturnCandidate, OutItems);
		CHECK(FoundReturnCandidate == -1);
	}

	SECTION("Check that VST nodes are getting parsed and semantically analyzed correctly.")
	{
		// NOTE: (YiLiangSiew) This is more of a "spot check" than a comprehensive test, but it will have to do for now.
		// Check that an integer was identified correctly.
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& IntDefinitionVstNode = Vst->GetChildren()[0];

			REQUIRE(IntDefinitionVstNode->IsA<Verse::Vst::Definition>());

			const Verse::Vst::TNodeRef<Verse::Vst::Node>& TypeSpecVstNode = IntDefinitionVstNode->GetChildren()[0];

			REQUIRE(TypeSpecVstNode->IsA<Verse::Vst::TypeSpec>());

			const Verse::Vst::TNodeRef<Verse::Vst::Node>& IntVstNodeIdentifier = TypeSpecVstNode->GetChildren()[1];

			REQUIRE(IntVstNodeIdentifier->IsA<Verse::Vst::Identifier>());

			const uLang::CAstNode* IntAstNode = IntVstNodeIdentifier->GetMappedAstNode();

			REQUIRE(IntAstNode != nullptr);
			REQUIRE(IntAstNode->GetNodeType() == uLang::EAstNodeType::Identifier_TypeAlias);

			const uLang::CExprIdentifierTypeAlias* IntIdentifierTypeAlias = static_cast<const uLang::CExprIdentifierTypeAlias*>(IntAstNode);
			const uLang::CNormalType& NormalType = IntIdentifierTypeAlias->_TypeAlias.GetType()->GetNormalType();

			CHECK(NormalType.GetKind() == uLang::ETypeKind::Int);
		}
		// Check that a function was identified correctly.
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& ProcDefinitionVstNode = Vst->GetChildren()[7];

			REQUIRE(ProcDefinitionVstNode->IsA<Verse::Vst::Definition>());

			const Verse::Vst::TNodeRef<Verse::Vst::Node>& TypeSpecVstNode = ProcDefinitionVstNode->GetChildren()[0];

			REQUIRE(TypeSpecVstNode->IsA<Verse::Vst::TypeSpec>());

			const Verse::Vst::TNodeRef<Verse::Vst::Node>& PrePostCallVstNode = TypeSpecVstNode->GetChildren()[0];

			REQUIRE(PrePostCallVstNode->IsA<Verse::Vst::PrePostCall>());

			const Verse::Vst::TNodeRef<Verse::Vst::Node>& ProcIdentifierVstNode = PrePostCallVstNode->GetChildren()[0];

			REQUIRE(ProcIdentifierVstNode->IsA<Verse::Vst::Identifier>());

			const uLang::CAstNode* ProcAstNode = ProcIdentifierVstNode->GetMappedAstNode();

			REQUIRE(ProcAstNode != nullptr);
		}
	}

	SECTION("The `minimal` package and module should have their filepaths set correctly.")
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& IntDefinitionVstNode = Vst->GetChildren()[0];

		REQUIRE(IntDefinitionVstNode->IsA<Verse::Vst::Definition>());

		const Verse::Vst::Node* SnippetVstNode = IntDefinitionVstNode->GetParent();

		REQUIRE(SnippetVstNode != nullptr);
		REQUIRE(SnippetVstNode->IsA<Verse::Vst::Snippet>());

		const Verse::Vst::Node* ModuleVstNode = SnippetVstNode->GetParent();

		REQUIRE(ModuleVstNode != nullptr);
		REQUIRE(ModuleVstNode->IsA<Verse::Vst::Module>());

		const Verse::Vst::Module& CurModule = ModuleVstNode->As<Verse::Vst::Module>();

		CHECK(!CurModule._FilePath.IsEmpty());

		const Verse::Vst::Node* PackageVstNode = ModuleVstNode->GetParent();

		REQUIRE(PackageVstNode != nullptr);
		REQUIRE(PackageVstNode->IsA<Verse::Vst::Package>());

		const Verse::Vst::Package& CurPackage = PackageVstNode->As<Verse::Vst::Package>();

		CHECK(!CurPackage._DirPath.IsEmpty());
	}

	SECTION("Classes as completion candidates should show up in member functions even if the class has no members")
	{
	}

	SECTION("Function parameters should return candidates filtered by the function parameter type")
	{
		// TODO: (YiLiangSiew) Finish this
	}

	SECTION("RHS candidates for expressions should filter by the LHS type if set")
	{
		// TODO: (YiLiangSiew) Finish this
	}

	SECTION("LHS candidates for expressions should not be filtered")
	{
		// TODO: (YiLiangSiew) Finish this
	}

	SECTION("Using macros should show the appropriate modules that are able to be imported")
	{
	}
}
};	  