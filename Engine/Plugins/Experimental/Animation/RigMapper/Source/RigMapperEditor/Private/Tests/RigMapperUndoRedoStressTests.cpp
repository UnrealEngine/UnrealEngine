// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "CrossRig/RigMapperPreviewViewModel.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "RigMapperAssetService.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionEditorToolkit.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperGraph/SRigMapperDefinitionGraphEditor.h"
#include "RigMapperGraphScriptTypes.h"
#include "RigMapperGraphService.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

namespace UE::RigMapper::EditorGraph::Tests::UndoRedoStress
{
	static const FString TestRoot = TEXT("/Temp/RigMapperUndoRedoStress");

	/**
	 * Routes the services' scoped transactions into a private buffer so the test leaves the editor's undo history
	 * untouched. Restore before unloading the test asset: the private buffer references it.
	 */
	class FScopedPrivateUndo
	{
	public:
		UE_NONCOPYABLE(FScopedPrivateUndo);

		FScopedPrivateUndo()
		{
			if (GEditor)
			{
				// The displaced buffer is no longer referenced by GEditor; keep it alive until restored.
				Displaced.Reset(GEditor->Trans);
				UTransBuffer* Buffer = NewObject<UTransBuffer>();
				Buffer->Initialize(4 * 1024 * 1024);
				Private.Reset(Buffer);
				GEditor->Trans = Buffer;
			}
		}

		~FScopedPrivateUndo()
		{
			Restore();
		}

		UTransBuffer* Get() const
		{
			return Private.Get();
		}

		void ClearHistory()
		{
			if (Private.IsValid())
			{
				Private->Reset(NSLOCTEXT("RigMapperUndoRedoStress", "ClearScopedPrivateUndo", "Clear test undo history"));
			}
		}

		void Restore()
		{
			if (!Private.IsValid())
			{
				return;
			}
			if (GEditor && GEditor->Trans == Private.Get())
			{
				GEditor->Trans = Displaced.Get();
			}
			Private->Reset(NSLOCTEXT("RigMapperUndoRedoStress", "DiscardScopedPrivateUndo", "Discard test undo history"));
			Private.Reset();
			Displaced.Reset();
		}

	private:
		TStrongObjectPtr<UTransactor> Displaced;
		TStrongObjectPtr<UTransBuffer> Private;
	};

	static FString MakeAssetPath(const FString& InPrefix)
	{
		return TestRoot + TEXT("/") + InPrefix + TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}

	static void DeleteSavedFile(const FString& InPackageName)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(InPackageName, FPackageName::GetAssetPackageExtension());
		IFileManager::Get().Delete(*Filename, false, true, true);
	}

	/** As the asset lifecycle tests: clears RF_Standalone on everything in the package so the next GC reclaims it. */
	static void ReleaseTestPackage(const FString& InPackageName)
	{
		if (UPackage* Package = FindPackage(nullptr, *InPackageName))
		{
			TArray<UObject*> Objects;
			GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::None);
			IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			for (UObject* Object : Objects)
			{
				if (AssetRegistry && Object->IsAsset() && AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(Object)).IsValid())
				{
					AssetRegistry->AssetDeleted(Object);
				}
				Object->ClearFlags(RF_Standalone);
			}
			Package->ClearFlags(RF_Standalone);
			Package->MarkAsGarbage();
		}
	}

	static FRigMapperScriptNodeSpec Spec(ERigMapperFeatureType InType, const FString& InName)
	{
		FRigMapperScriptNodeSpec Result;
		Result.NodeType = InType;
		Result.Name = InName;
		return Result;
	}

	static FRigMapperScriptLinkSpec Link(const FString& InFrom, const FString& InTo, int32 InIndex = 0)
	{
		FRigMapperScriptLinkSpec Result;
		Result.FromName = InFrom;
		Result.ToName = InTo;
		Result.InputIndex = InIndex;
		return Result;
	}

	/** What the graph holds at one point of the undo history, compared after every undo or redo that returns to it. */
	struct FGraphState
	{
		int32 NodeCount = 0;
		int32 LinkCount = 0;
		uint32 CompiledHash = 0;
		bool bOutOfSync = false;
		/** "<type>:<name>" per definition node, sorted. */
		TArray<FString> TypedNames;
		/** Plain node names, for selecting them. */
		TArray<FString> Names;
	};

	static FGraphState CaptureState(URigMapperDefinitionEditorGraph& InGraph)
	{
		FGraphState State;
		for (UEdGraphNode* Node : InGraph.Nodes)
		{
			const URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node);
			if (!RigMapperNode)
			{
				continue;
			}
			++State.NodeCount;
			State.TypedNames.Add(FString::Printf(TEXT("%d:%s"), static_cast<int32>(RigMapperNode->GetNodeType()), *RigMapperNode->NodeName));
			State.Names.Add(RigMapperNode->NodeName);
			for (const UEdGraphPin* Pin : RigMapperNode->Pins)
			{
				if (Pin && Pin->Direction == EGPD_Output)
				{
					State.LinkCount += Pin->LinkedTo.Num();
				}
			}
		}
		State.TypedNames.Sort();
		// A scratch compile is what the preview and the sync state are computed from; it never touches the asset.
		URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
		InGraph.ApplyToDefinition(Scratch);
		State.CompiledHash = Scratch->ComputeContentHash();
		State.bOutOfSync = InGraph.IsDefinitionOutOfSync();
		return State;
	}

	/**
	 * Checks that the graph, its lookup maps, its pins and what the open editor caches agree with each other and with the
	 * state recorded when the history was at this point. Stops at the first broken invariant of a kind, so one failure does
	 * not flood the log, and never dereferences a selected object before finding it in the graph.
	 */
	static bool ExpectState(FAutomationTestBase& InTest, URigMapperDefinition* InDefinition, URigMapperDefinitionEditorGraph* InGraph,
		FRigMapperDefinitionEditorToolkit* InToolkit, const FGraphState& InExpected, bool bAfterUndoRedo, const FString& InStep)
	{
		if (!InTest.TestNotNull(*FString::Printf(TEXT("%s: the editor is still open"), *InStep), InToolkit)
			|| !InTest.TestTrue(*FString::Printf(TEXT("%s: the definition keeps its editor graph"), *InStep),
				InDefinition->EditorGraph == InGraph && IsValid(InGraph)))
		{
			return false;
		}
		const TSharedPtr<SRigMapperDefinitionGraphEditor> GraphEditor = InToolkit->GetGraphEditorWidget();
		if (!InTest.TestTrue(*FString::Printf(TEXT("%s: the graph widget edits the definition's graph"), *InStep),
			GraphEditor.IsValid() && GraphEditor->GetEditorGraphObject() == InGraph))
		{
			return false;
		}
		InTest.TestTrue(*FString::Printf(TEXT("%s: the preview model is alive"), *InStep), InToolkit->GetPreviewViewModel().IsValid());

		// Address comparison only: an object the graph no longer holds may already be freed.
		const TSet<UObject*> Selection = GraphEditor->GetSelectedNodes();
		bool bSelectionInGraph = true;
		for (UObject* Selected : Selection)
		{
			bool bFound = false;
			for (UEdGraphNode* Node : InGraph->Nodes)
			{
				if (Node == Selected)
				{
					bFound = true;
					break;
				}
			}
			bSelectionInGraph &= bFound;
		}
		if (!InTest.TestTrue(*FString::Printf(TEXT("%s: every selected node is still in the graph"), *InStep), bSelectionInGraph))
		{
			return false;
		}
		if (bAfterUndoRedo)
		{
			InTest.TestEqual(*FString::Printf(TEXT("%s: undo/redo clears the graph selection"), *InStep), Selection.Num(), 0);
			InTest.TestEqual(*FString::Printf(TEXT("%s: undo/redo leaves no node selected in the editor"), *InStep),
				InToolkit->GetSelectedNodeNames().Num(), 0);
		}

		bool bNodesValid = true;
		bool bMapsValid = true;
		bool bPinsValid = true;
		bool bLinksValid = true;
		int32 RigMapperNodeCount = 0;
		for (UEdGraphNode* Node : InGraph->Nodes)
		{
			if (!Node || !IsValid(Node) || Node->GetOuter() != InGraph)
			{
				bNodesValid = false;
				continue;
			}
			URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node);
			if (!RigMapperNode)
			{
				continue;
			}
			++RigMapperNodeCount;
			const ERigMapperFeatureType Type = RigMapperNode->GetNodeType();
			const bool bIsOutput = Type == ERigMapperFeatureType::Output || Type == ERigMapperFeatureType::NullOutput;
			const URigMapperDefinitionEditorGraphNode* Mapped = bIsOutput
				? InGraph->FindOutputNodeByName(RigMapperNode->NodeName)
				: InGraph->FindFeatureNodeByName(RigMapperNode->NodeName);
			bMapsValid &= Mapped == RigMapperNode;

			// The cached pin arrays the node compiles and links through must be pins it owns now.
			for (UEdGraphPin* InputPin : RigMapperNode->GetInputPins())
			{
				bPinsValid &= InputPin != nullptr && RigMapperNode->Pins.Contains(InputPin);
			}
			if (UEdGraphPin* OutputPin = RigMapperNode->GetOutputPin())
			{
				bPinsValid &= RigMapperNode->Pins.Contains(OutputPin);
			}
			for (UEdGraphPin* Pin : RigMapperNode->Pins)
			{
				if (!Pin)
				{
					bPinsValid = false;
					continue;
				}
				for (UEdGraphPin* Linked : Pin->LinkedTo)
				{
					UEdGraphNode* LinkedOwner = Linked ? Linked->GetOwningNode() : nullptr;
					bLinksValid &= LinkedOwner != nullptr && InGraph->Nodes.Contains(LinkedOwner) && Linked->LinkedTo.Contains(Pin);
				}
			}
		}
		int32 MappedCount = 0;
		for (const ERigMapperFeatureType Type : { ERigMapperFeatureType::Input, ERigMapperFeatureType::Multiply, ERigMapperFeatureType::MathOp,
			ERigMapperFeatureType::WeightedSum, ERigMapperFeatureType::SDK, ERigMapperFeatureType::Output, ERigMapperFeatureType::NullOutput })
		{
			MappedCount += InGraph->GetNodesByType(Type).Num();
		}
		bool bOk = InTest.TestTrue(*FString::Printf(TEXT("%s: no null, garbage or foreign node in the graph"), *InStep), bNodesValid);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: the node maps resolve every node to itself"), *InStep), bMapsValid);
		bOk &= InTest.TestEqual(*FString::Printf(TEXT("%s: the node maps hold exactly the graph's nodes"), *InStep),
			MappedCount, RigMapperNodeCount);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: cached pins are the nodes' own pins"), *InStep), bPinsValid);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: every link joins two graph nodes both ways"), *InStep), bLinksValid);
		if (!bOk)
		{
			return false;
		}

		const FGraphState Current = CaptureState(*InGraph);
		bOk &= InTest.TestEqual(*FString::Printf(TEXT("%s: node count"), *InStep), Current.NodeCount, InExpected.NodeCount);
		bOk &= InTest.TestEqual(*FString::Printf(TEXT("%s: link count"), *InStep), Current.LinkCount, InExpected.LinkCount);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: node names and types"), *InStep), Current.TypedNames == InExpected.TypedNames);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: the graph compiles to the recorded mapping"), *InStep),
			Current.CompiledHash == InExpected.CompiledHash);
		bOk &= InTest.TestTrue(*FString::Printf(TEXT("%s: unapplied-edits state"), *InStep), Current.bOutOfSync == InExpected.bOutOfSync);
		return bOk;
	}

	/** Selects every node of InState, as a user would before undoing, so an undo that removes one must not leave it selected. */
	static void SelectNodes(FAutomationTestBase& InTest, URigMapperDefinition* InDefinition, const FGraphState& InState, const FString& InStep)
	{
		if (InState.Names.IsEmpty())
		{
			return;
		}
		const FRigMapperScriptSelectionResult Selected = URigMapperGraphService::SelectNodes(InDefinition, InState.Names);
		InTest.TestTrue(*FString::Printf(TEXT("%s: select %s (%s)"), *InStep, *FString::Join(InState.Names, TEXT(",")), *Selected.Status),
			Selected.bSucceeded);
	}

	/**
	 * One hotkey press: the transaction is replayed through the editor's undo buffer, then the toolkit is notified. The
	 * private buffer is not bound to the editor's undo-client broadcast, so the toolkit is told directly, with the same call.
	 */
	static bool Step(FScopedPrivateUndo& InUndo, FRigMapperDefinitionEditorToolkit* InToolkit, bool bUndo)
	{
		UTransBuffer* Buffer = InUndo.Get();
		const bool bApplied = Buffer && (bUndo ? Buffer->Undo() : Buffer->Redo());
		if (bApplied && InToolkit)
		{
			if (bUndo)
			{
				InToolkit->PostUndo(true);
			}
			else
			{
				InToolkit->PostRedo(true);
			}
		}
		return bApplied;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperUndoRedoStressTest,
	"RigMapper.UndoRedo.Stress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperUndoRedoStressTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::UndoRedoStress;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("SKIPPED undo/redo stress: an idle editor is required for undo."));
		return true;
	}

	FScopedPrivateUndo PrivateUndo;
	const FString AssetPath = MakeAssetPath(TEXT("RM_UndoRedoStress"));
	ON_SCOPE_EXIT
	{
		PrivateUndo.Restore();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	URigMapperDefinition* Definition = Created.Definition;

	// Opened before editing, as a user adds nodes in the editor, so every edit and replay reaches the open toolkit.
	const FRigMapperScriptAssetInfo Opened = URigMapperAssetService::OpenDefinitionAtPath(Created.AssetPath);
	if (!TestTrue(*FString::Printf(TEXT("OpenDefinitionAtPath succeeds: %s"), *Opened.Status), Opened.bSucceeded))
	{
		return false;
	}
	// Closing the toolkit validates the definition, and the replayed graph is not a complete mapping, so the close reports
	// these on purpose. Any number, because the close can validate more than once.
	AddExpectedErrorPlain(TEXT("Not enough inputs"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedErrorPlain(TEXT("Not enough outputs"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedErrorPlain(TEXT("Failed to validate definition"), EAutomationExpectedErrorFlags::Contains, 0);
	ON_SCOPE_EXIT
	{
		if (Definition && UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition))
		{
			URigMapperAssetService::CloseDefinition(Definition, true);
		}
	};
	FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition);
	if (!TestNotNull(TEXT("The definition editor is open"), Toolkit))
	{
		return false;
	}
	// A restored layout can have the graph tab closed; selecting nodes needs it open.
	if (const TSharedPtr<FTabManager> Tabs = Toolkit->GetTabManager())
	{
		Tabs->TryInvokeTab(FTabId(TEXT("RigMapperEditor_DefinitionGraphView")));
	}
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("The open editor has a graph"), Graph))
	{
		return false;
	}

	// States[N] is the graph after N edits; undoing back to N must restore exactly it.
	PrivateUndo.ClearHistory();
	TArray<FGraphState> States;
	States.Add(CaptureState(*Graph));
	if (!TestTrue(TEXT("Add input A"), URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded))
	{
		return false;
	}
	States.Add(CaptureState(*Graph));
	if (!TestTrue(TEXT("Add weighted sum Blend"),
		URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded))
	{
		return false;
	}
	States.Add(CaptureState(*Graph));
	if (!TestTrue(TEXT("Add output Y"), URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("Y"))).bSucceeded))
	{
		return false;
	}
	States.Add(CaptureState(*Graph));
	if (!TestTrue(TEXT("Connect A to Blend"), URigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend"))).bSucceeded))
	{
		return false;
	}
	States.Add(CaptureState(*Graph));
	if (!TestTrue(TEXT("Connect Blend to Y"), URigMapperGraphService::Connect(Definition, Link(TEXT("Blend"), TEXT("Y"))).bSucceeded))
	{
		return false;
	}
	States.Add(CaptureState(*Graph));
	const int32 Top = States.Num() - 1;
	if (!TestEqual(TEXT("Each edit is exactly one undo entry"), PrivateUndo.Get()->GetQueueLength(), Top)
		|| !TestEqual(TEXT("The built graph holds three nodes"), States[Top].NodeCount, 3)
		|| !TestEqual(TEXT("The built graph holds two links"), States[Top].LinkCount, 2)
		|| !ExpectState(*this, Definition, Graph, Toolkit, States[Top], false, TEXT("Built")))
	{
		return false;
	}

	int32 Depth = Top;
	// Alternating presses at the top of the history, with the whole graph selected before every press.
	for (int32 Cycle = 0; Cycle < 25; ++Cycle)
	{
		for (const bool bUndo : { true, false })
		{
			const FString StepName = FString::Printf(TEXT("Alternate %d %s"), Cycle, bUndo ? TEXT("undo") : TEXT("redo"));
			SelectNodes(*this, Definition, States[Depth], StepName);
			if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, bUndo)))
			{
				return false;
			}
			Depth += bUndo ? -1 : 1;
			if (!ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, StepName))
			{
				return false;
			}
		}
	}

	// Undo everything, then redo everything, several times: every node is removed and restored with its links.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		for (const bool bUndo : { true, false })
		{
			for (int32 Index = 0; Index < Top; ++Index)
			{
				const FString StepName = FString::Printf(TEXT("Pass %d %s %d"), Pass, bUndo ? TEXT("undo") : TEXT("redo"), Index);
				SelectNodes(*this, Definition, States[Depth], StepName);
				if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, bUndo)))
				{
					return false;
				}
				Depth += bUndo ? -1 : 1;
				if (!ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, StepName))
				{
					return false;
				}
			}
		}
	}

	// Rapid presses in the middle of the history, where node additions rather than links are replayed.
	for (int32 Index = 0; Index < 2; ++Index)
	{
		if (!TestTrue(TEXT("Undo a link"), Step(PrivateUndo, Toolkit, true)))
		{
			return false;
		}
		--Depth;
		if (!ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, FString::Printf(TEXT("Undo link %d"), Index)))
		{
			return false;
		}
	}
	for (int32 Cycle = 0; Cycle < 20; ++Cycle)
	{
		for (const bool bUndo : { true, true, false, false })
		{
			const FString StepName = FString::Printf(TEXT("Middle %d %s"), Cycle, bUndo ? TEXT("undo") : TEXT("redo"));
			SelectNodes(*this, Definition, States[Depth], StepName);
			if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, bUndo)))
			{
				return false;
			}
			Depth += bUndo ? -1 : 1;
			if (!ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, StepName))
			{
				return false;
			}
		}
	}

	// Undo the add of Y while it is selected, then make a new edit: the redo history holding Y is dropped, so after a
	// collection nothing may still reach the Y node.
	SelectNodes(*this, Definition, States[Depth], TEXT("Before truncation"));
	if (!TestTrue(TEXT("Undo the add of Y"), Step(PrivateUndo, Toolkit, true)))
	{
		return false;
	}
	--Depth;
	if (!ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, TEXT("Y undone")))
	{
		return false;
	}
	if (!TestTrue(TEXT("Add output Z, dropping the redo history"),
		URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("Z"))).bSucceeded))
	{
		return false;
	}
	UTransBuffer* Buffer = PrivateUndo.Get();
	TestFalse(TEXT("Nothing is left to redo after the new edit"), Buffer->Redo());
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	const FGraphState Truncated = CaptureState(*Graph);
	TestFalse(TEXT("The dropped Y node is gone"), Truncated.Names.Contains(TEXT("Y")));
	TestTrue(TEXT("Z was added"), Truncated.Names.Contains(TEXT("Z")));
	if (!ExpectState(*this, Definition, Graph, Toolkit, Truncated, false, TEXT("Truncated")))
	{
		return false;
	}
	for (int32 Cycle = 0; Cycle < 20; ++Cycle)
	{
		for (const bool bUndo : { true, false })
		{
			const FString StepName = FString::Printf(TEXT("Truncated %d %s"), Cycle, bUndo ? TEXT("undo") : TEXT("redo"));
			SelectNodes(*this, Definition, bUndo ? Truncated : States[Depth], StepName);
			if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, bUndo)))
			{
				return false;
			}
			if (!ExpectState(*this, Definition, Graph, Toolkit, bUndo ? States[Depth] : Truncated, true, StepName))
			{
				return false;
			}
		}
	}

	// Finally back to the empty graph and forward again across the truncation point.
	if (!TestTrue(TEXT("Undo the add of Z"), Step(PrivateUndo, Toolkit, true))
		|| !ExpectState(*this, Definition, Graph, Toolkit, States[Depth], true, TEXT("Z undone")))
	{
		return false;
	}
	for (int32 Index = Depth; Index > 0; --Index)
	{
		const FString StepName = FString::Printf(TEXT("Final undo to %d"), Index - 1);
		SelectNodes(*this, Definition, States[Index], StepName);
		if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, true))
			|| !ExpectState(*this, Definition, Graph, Toolkit, States[Index - 1], true, StepName))
		{
			return false;
		}
	}
	TestFalse(TEXT("The history starts at the empty graph"), Buffer->Undo());
	for (int32 Index = 1; Index <= Depth; ++Index)
	{
		const FString StepName = FString::Printf(TEXT("Final redo to %d"), Index);
		if (!TestTrue(*FString::Printf(TEXT("%s applies"), *StepName), Step(PrivateUndo, Toolkit, false))
			|| !ExpectState(*this, Definition, Graph, Toolkit, States[Index], true, StepName))
		{
			return false;
		}
	}
	TestTrue(TEXT("The redo of Z applies"), Step(PrivateUndo, Toolkit, false));
	return ExpectState(*this, Definition, Graph, Toolkit, Truncated, true, TEXT("Final"));
}

#endif // WITH_DEV_AUTOMATION_TESTS
