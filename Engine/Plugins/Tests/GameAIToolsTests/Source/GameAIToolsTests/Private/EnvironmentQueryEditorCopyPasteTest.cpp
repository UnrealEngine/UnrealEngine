// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIGraphTypes.h"
#include "EdGraph/EdGraphPin.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Dot.h"
#include "EnvironmentQueryEditor.h"
#include "EnvironmentQueryGraph.h"
#include "EnvironmentQueryGraphNode_Option.h"
#include "EnvironmentQueryGraphNode_Root.h"
#include "EnvironmentQueryGraphNode_Test.h"
#include "GameAIToolsTestHelpers.h"
#include "GraphEditor.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "ScopedAssetEditor.h"
#include "ScopedClipboard.h"
#include "Templates/UniquePtr.h"
#include "ToolkitCommandDriver.h"
#include "UObject/Package.h"
#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::GameAIToolsTests::Private
{
	TArray<UEnvironmentQueryGraphNode_Option*> GetOptions(const UEnvironmentQueryGraph& Graph)
	{
		TArray<UEnvironmentQueryGraphNode_Option*> Options;
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (UEnvironmentQueryGraphNode_Option* Option = Cast<UEnvironmentQueryGraphNode_Option>(Node))
			{
				Options.Add(Option);
			}
		}
		return Options;
	}

	int32 CountOptions(const UEnvironmentQueryGraph& Graph)
	{
		return GetOptions(Graph).Num();
	}

	// Class, subnode count and the settings the test sets, in one line.
	FString DescribeQueryNode(const UAIGraphNode& Node)
	{
		FString Line = FString::Printf(TEXT("%s instance=%s subnodes=%d"), *Node.GetClass()->GetName()
			, *GetNameSafe(Node.NodeInstance ? Node.NodeInstance->GetClass() : nullptr), Node.SubNodes.Num());
		if (const UEnvQueryTest* Test = Cast<UEnvQueryTest>(Node.NodeInstance))
		{
			Line += FString::Printf(TEXT(" purpose=%d"), static_cast<int32>(Test->TestPurpose));
		}
		if (const UEnvQueryOption* Option = Cast<UEnvQueryOption>(Node.NodeInstance))
		{
			Line += FString::Printf(TEXT(" generator=%s tests=%d")
				, *GetNameSafe(Option->Generator ? Option->Generator->GetClass() : nullptr), Option->Tests.Num());
		}
		Line += FString::Printf(TEXT(" links_in=%d links_out=%d"), Node.GetInputPin() ? Node.GetInputPin()->LinkedTo.Num() : 0
			, Node.GetOutputPin() ? Node.GetOutputPin()->LinkedTo.Num() : 0);
		return Line;
	}

	// Counts the LogProperty "unresolved reference" warnings logged while it lives.
	class FUnresolvedReferenceCounter : public FOutputDevice
	{
	public:
		FUnresolvedReferenceCounter()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FUnresolvedReferenceCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Verbosity == ELogVerbosity::Warning && Category == TEXT("LogProperty") && FCString::Strstr(Message, TEXT("unresolved reference")))
			{
				++Count;
			}
		}

		// unbuffered, so the count is current once the logging call returns
		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		int32 GetCount() const
		{
			return Count.load();
		}

	private:
		std::atomic<int32> Count = 0;
	};
}

/**
 * Toolkit parity for the AIGraph copy and paste extraction: the EQS editor's copy, paste, cut and duplicate commands
 * carry an option with its tests the way they did before, with test settings intact and new instances.
 * Every case builds its own query and opens its own editor.
 * Logs one line per node per step so two runs can be diffed.
 * Needs the editor UI; a session without it fails each case rather than skipping it.
 * The clipboard is the engine's in-process buffer.
 */
BEGIN_DEFINE_SPEC(FEnvironmentQueryEditorCopyPasteSpec, "System.AI.Editor.EnvironmentQuery.CopyPasteThroughToolkit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	UEnvQuery* Query = nullptr;
	TUniquePtr<UE::GameAIToolsTests::FScopedAssetEditor> OpenEditor;
	FEnvironmentQueryEditor* Toolkit = nullptr;
	TSharedPtr<SGraphEditor> GraphEditor;
	UEnvironmentQueryGraph* Graph = nullptr;
	UEnvironmentQueryGraphNode_Root* Root = nullptr;
	UEnvironmentQueryGraphNode_Option* Option = nullptr;
	UEnvQueryTest* SecondTest = nullptr;
	TUniquePtr<UE::GameAIToolsTests::FToolkitCommandDriver> Driver;
	TUniquePtr<UE::GameAIToolsTests::FScopedClipboard> Clipboard;

	/**
	 * An option with a Simple Grid generator and one test per class, built the way the editor's add actions do it.
	 * Linked below the root when asked, unlinked otherwise.
	 */
	UEnvironmentQueryGraphNode_Option* AddOption(TConstArrayView<UClass*> TestClasses, bool bLinkToRoot);

	/**
	 * Builds one option with a Distance test and a scoring Dot test in a fresh transient query, opens the query's editor and empties the clipboard.
	 * False after failing the case when the editor shows no graph tab or the option did not build.
	 */
	bool OpenOptionInEditor();

	/** Closes the editor and lets the query go. */
	void CloseEditor();

END_DEFINE_SPEC(FEnvironmentQueryEditorCopyPasteSpec)

UEnvironmentQueryGraphNode_Option* FEnvironmentQueryEditorCopyPasteSpec::AddOption(TConstArrayView<UClass*> TestClasses, bool bLinkToRoot)
{
	UEnvironmentQueryGraphNode_Option* NewOption = NewObject<UEnvironmentQueryGraphNode_Option>(Graph, NAME_None, RF_Transactional);
	NewOption->ClassData = FGraphNodeClassData(UEnvQueryGenerator_SimpleGrid::StaticClass(), FString());
	NewOption->CreateNewGuid();
	Graph->AddNode(NewOption, /*bUserAction*/false, /*bSelectNewNode*/false);
	NewOption->PostPlacedNewNode();
	NewOption->AllocateDefaultPins();
	constexpr int32 OptionSpacing = 300;
	constexpr int32 OptionRowOffset = 100;
	NewOption->NodePosX = Root->NodePosX + UE::GameAIToolsTests::Private::CountOptions(*Graph) * OptionSpacing;
	NewOption->NodePosY = Root->NodePosY + OptionRowOffset;
	if (bLinkToRoot)
	{
		Root->GetOutputPin()->MakeLinkTo(NewOption->GetInputPin());
	}
	for (UClass* TestClass : TestClasses)
	{
		UEnvironmentQueryGraphNode_Test* TestNode = NewObject<UEnvironmentQueryGraphNode_Test>(Graph, NAME_None, RF_Transactional);
		TestNode->ClassData = FGraphNodeClassData(TestClass, FString());
		NewOption->AddSubNode(TestNode, Graph);
	}
	Graph->UpdateAsset();
	return NewOption;
}

bool FEnvironmentQueryEditorCopyPasteSpec::OpenOptionInEditor()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;

	UPackage* Package = CreatePackage(TEXT("/Temp/EnvironmentQueryEditorCopyPasteTest/Query"));
	Package->SetFlags(RF_Transient);
	Query = NewObject<UEnvQuery>(Package, MakeUniqueObjectName(Package, UEnvQuery::StaticClass(), TEXT("Query"))
		, RF_Public | RF_Standalone | RF_Transactional);

	OpenEditor = MakeUnique<FScopedAssetEditor>(*Query);
	IAssetEditorInstance* Instance = OpenEditor->GetInstance();
	if (!TestTrue(TEXT("The query opened in the Environment Query editor"), Instance && Instance->GetEditorName() == TEXT("Environment Query")))
	{
		return false;
	}
	Toolkit = static_cast<FEnvironmentQueryEditor*>(Instance);
	GraphEditor = FindGraphEditor(Toolkit, TEXT("EnvironmentQueryEditor_UpdateGraph"));
	if (!TestTrue(TEXT("The toolkit shows its graph tab"), GraphEditor.IsValid()))
	{
		return false;
	}
	Graph = Cast<UEnvironmentQueryGraph>(Query->EdGraph);
	if (!TestNotNull(TEXT("The toolkit created the graph"), Graph))
	{
		return false;
	}
	Root = FindFirstNode<UEnvironmentQueryGraphNode_Root>(*Graph);
	if (!TestNotNull(TEXT("Root node"), Root))
	{
		return false;
	}

	Option = AddOption({ UEnvQueryTest_Distance::StaticClass(), UEnvQueryTest_Dot::StaticClass() }, /*bLinkToRoot*/true);
	if (!TestEqual(TEXT("Two tests on the option"), Option->SubNodes.Num(), 2))
	{
		return false;
	}
	SecondTest = Cast<UEnvQueryTest>(Option->SubNodes[1]->NodeInstance);
	if (!TestNotNull(TEXT("Second test instance"), SecondTest))
	{
		return false;
	}
	SecondTest->TestPurpose = EEnvTestPurpose::Score;
	Graph->UpdateAsset();
	TestEqual(TEXT("One option compiled"), Query->GetOptions().Num(), 1);

	Driver = MakeUnique<FToolkitCommandDriver>(*this, *Toolkit, GraphEditor.ToSharedRef(), *Graph, [this]()
	{
		return TArray<UAIGraphNode*>(GetOptions(*Graph));
	}, &DescribeQueryNode);
	Driver->LogStep(TEXT("built"));
	Clipboard = MakeUnique<FScopedClipboard>(*this);
	return Clipboard->IsInProcess();
}

void FEnvironmentQueryEditorCopyPasteSpec::CloseEditor()
{
	// the widget reference goes before the editor closes
	Driver.Reset();
	GraphEditor.Reset();
	Toolkit = nullptr;
	Clipboard.Reset();
	OpenEditor.Reset();
	if (Query)
	{
		Query->ClearFlags(RF_Standalone);
	}
	Query = nullptr;
	Graph = nullptr;
	Root = nullptr;
	Option = nullptr;
	SecondTest = nullptr;
}

void FEnvironmentQueryEditorCopyPasteSpec::Define()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;

	AfterEach([this]()
	{
		CloseEditor();
	});

	Describe(TEXT("Graph commands"), [this]()
	{
		It(TEXT("Copy and paste add an unlinked copy of the option with its tests and settings on new instances"), [this]()
		{
			if (!OpenOptionInEditor())
			{
				return;
			}
			Driver->CopyAll();
			if (!TestTrue(TEXT("The copy reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->Paste(TEXT("pasted"));
			const TArray<UEnvironmentQueryGraphNode_Option*> Options = GetOptions(*Graph);
			if (!TestEqual(TEXT("Paste added one option"), Options.Num(), 2))
			{
				return;
			}
			UEnvironmentQueryGraphNode_Option* Copy = Options[0] == Option ? Options[1] : Options[0];
			const FGraphPanelSelectionSet& AfterPaste = GraphEditor->GetSelectedNodes();
			TestTrue(TEXT("The pasted option is selected"), AfterPaste.Contains(Copy));
			TestFalse(TEXT("The original option is not selected"), AfterPaste.Contains(Option));
			for (UAIGraphNode* SubNode : Copy->SubNodes)
			{
				TestFalse(TEXT("Pasted subnodes are not in the selection"), AfterPaste.Contains(SubNode));
			}
			if (TestEqual(TEXT("Root still has one child link"), Root->GetOutputPin()->LinkedTo.Num(), 1))
			{
				TestTrue(TEXT("Root still links to the original option"), Root->GetOutputPin()->LinkedTo[0]->GetOwningNode() == Option);
			}
			if (!TestEqual(TEXT("Copy carries both tests"), Copy->SubNodes.Num(), 2))
			{
				return;
			}
			TestTrue(TEXT("Copied first subnode points at the copy"), Copy->SubNodes[0]->ParentNode == Copy);
			TestTrue(TEXT("Copied second subnode points at the copy"), Copy->SubNodes[1]->ParentNode == Copy);
			const UEnvQueryTest* CopiedSecond = Cast<UEnvQueryTest>(Copy->SubNodes[1]->NodeInstance);
			if (TestNotNull(TEXT("Copied second test has an instance"), CopiedSecond))
			{
				TestTrue(TEXT("Copied test instance is not the original's"), CopiedSecond != SecondTest);
				TestTrue(TEXT("Copied test instance is of the same class"), CopiedSecond->GetClass() == SecondTest->GetClass());
				TestTrue(TEXT("Copied test instance keeps the scoring purpose"), CopiedSecond->TestPurpose == EEnvTestPurpose::Score);
				TestTrue(TEXT("Copied test instance belongs to the query"), CopiedSecond->GetOuter() == Query);
			}
			Graph->UpdateAsset();
			TestEqual(TEXT("Unlinked copy does not compile into the query"), Query->GetOptions().Num(), 1);
		});

		It(TEXT("Copy leaves the source option's compiled tests in place and paste logs no unresolved reference"), [this]()
		{
			if (!OpenOptionInEditor())
			{
				return;
			}
			const UEnvQueryOption* SourceOption = Cast<UEnvQueryOption>(Option->NodeInstance);
			if (!TestNotNull(TEXT("The option has an instance"), SourceOption))
			{
				return;
			}
			const TArray<TObjectPtr<UEnvQueryTest>> TestsBeforeCopy = SourceOption->Tests;
			TestEqual(TEXT("The source option compiled both tests"), TestsBeforeCopy.Num(), 2);
			FUnresolvedReferenceCounter UnresolvedReferences;
			Driver->CopyAll();
			TestTrue(TEXT("Copy leaves the source option's compiled tests unchanged"), SourceOption->Tests == TestsBeforeCopy);
			if (!TestTrue(TEXT("The copy reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->Paste(TEXT("pasted"));
			TestEqual(TEXT("Paste added one option"), CountOptions(*Graph), 2);
			TestEqual(TEXT("Copy and paste log no unresolved reference"), UnresolvedReferences.GetCount(), 0);
		});

		It(TEXT("Cut removes the option and paste brings it back with its tests, unlinked"), [this]()
		{
			if (!OpenOptionInEditor())
			{
				return;
			}
			Driver->CutAll();
			TestEqual(TEXT("Cut removed the option"), CountOptions(*Graph), 0);
			TestTrue(TEXT("Root survives a cut"), Graph->Nodes.Contains(Root));
			TestEqual(TEXT("Root is unlinked after the cut"), Root->GetOutputPin()->LinkedTo.Num(), 0);
			if (!TestTrue(TEXT("The cut reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->Paste(TEXT("pasted after cut"));
			const TArray<UEnvironmentQueryGraphNode_Option*> Options = GetOptions(*Graph);
			if (!TestEqual(TEXT("Paste after cut restores the option"), Options.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("The pasted option keeps its tests"), Options[0]->SubNodes.Num(), 2);
			TestEqual(TEXT("Root stays unlinked after the paste"), Root->GetOutputPin()->LinkedTo.Num(), 0);
		});

		It(TEXT("Duplicate doubles the options through the clipboard and leaves the original linked to the root"), [this]()
		{
			if (!OpenOptionInEditor())
			{
				return;
			}
			Driver->DuplicateAll();
			TestTrue(TEXT("The duplicate went through the clipboard"), FScopedClipboard::HoldsCopiedNodes());
			TestEqual(TEXT("Duplicate doubles the options"), CountOptions(*Graph), 2);
			if (TestEqual(TEXT("Root still has one child link"), Root->GetOutputPin()->LinkedTo.Num(), 1))
			{
				TestTrue(TEXT("Root still links to the original option"), Root->GetOutputPin()->LinkedTo[0]->GetOwningNode() == Option);
			}
		});

		It(TEXT("A lone test pastes onto the single selected option and onto neither of two selected options"), [this]()
		{
			if (!OpenOptionInEditor())
			{
				return;
			}
			UEnvironmentQueryGraphNode_Option* Target = AddOption({}, /*bLinkToRoot*/false);
			UEnvironmentQueryGraphNode_Option* Second = AddOption({}, /*bLinkToRoot*/false);
			TestEqual(TEXT("Three options to paste a lone test among"), CountOptions(*Graph), 3);
			Driver->Copy({ Option->SubNodes[1] });
			if (!TestTrue(TEXT("The copy reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->PasteOnto({ Target }, TEXT("pasted lone test"));
			if (TestEqual(TEXT("A lone test pastes onto the selected option"), Target->SubNodes.Num(), 1))
			{
				const UEnvQueryTest* PastedTest = Cast<UEnvQueryTest>(Target->SubNodes[0]->NodeInstance);
				if (TestNotNull(TEXT("The pasted test has an instance"), PastedTest))
				{
					TestTrue(TEXT("The pasted test instance is not the original's"), PastedTest != SecondTest);
					TestTrue(TEXT("The pasted test instance is of the same class"), PastedTest->GetClass() == SecondTest->GetClass());
					TestTrue(TEXT("The pasted test instance keeps the scoring purpose"), PastedTest->TestPurpose == EEnvTestPurpose::Score);
				}
			}
			TestEqual(TEXT("The source option keeps its tests"), Option->SubNodes.Num(), 2);
			TestEqual(TEXT("No option was added by the subnode paste"), CountOptions(*Graph), 3);
			Driver->PasteOnto({ Target, Second }, TEXT("pasted lone test, two selected"));
			TestEqual(TEXT("With two options selected the lone test attaches to neither (first)"), Target->SubNodes.Num(), 1);
			TestEqual(TEXT("With two options selected the lone test attaches to neither (second)"), Second->SubNodes.Num(), 0);
			TestEqual(TEXT("And no option was added"), CountOptions(*Graph), 3);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
