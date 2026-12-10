// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Decorators/BTDecorator_Cooldown.h"
#include "BehaviorTree/Services/BTService_DefaultFocus.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "BehaviorTreeDecoratorGraph.h"
#include "BehaviorTreeDecoratorGraphNode_Decorator.h"
#include "BehaviorTreeDecoratorGraphNode_Logic.h"
#include "BehaviorTreeEditor.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode_Composite.h"
#include "BehaviorTreeGraphNode_CompositeDecorator.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BehaviorTreeGraphNode_Service.h"
#include "BehaviorTreeGraphNode_SubtreeTask.h"
#include "BehaviorTreeGraphNode_Task.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "GameAIToolsTestHelpers.h"
#include "GraphEditor.h"
#include "Misc/AutomationTest.h"
#include "ScopedAssetEditor.h"
#include "ScopedClipboard.h"
#include "Templates/UniquePtr.h"
#include "ToolkitCommandDriver.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::GameAIToolsTests::Private
{
	/** Horizontal gap between siblings and the rows the branch's nodes sit on: the selector under the root, its children and the sequence's child. */
	constexpr int32 SiblingSpacing = 300;
	constexpr int32 SelectorRowY = 100;
	constexpr int32 SelectorChildRowY = 200;
	constexpr int32 SequenceChildRowY = 300;

	// Main-graph nodes other than the root, in graph order.
	TArray<UBehaviorTreeGraphNode*> GetBranchNodes(const UBehaviorTreeGraph& Graph)
	{
		TArray<UBehaviorTreeGraphNode*> Nodes;
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			UBehaviorTreeGraphNode* BTNode = Cast<UBehaviorTreeGraphNode>(Node);
			if (BTNode && !BTNode->IsA<UBehaviorTreeGraphNode_Root>())
			{
				Nodes.Add(BTNode);
			}
		}
		return Nodes;
	}

	// A node linked under Parent on row PosY, one SiblingSpacing right of Parent's last child.
	template <typename TGraphNode>
	TGraphNode* SpawnNode(UBehaviorTreeGraph& Graph, UClass* InstanceClass, UBehaviorTreeGraphNode* Parent, int32 PosY)
	{
		const int32 PosX = Parent ? Parent->NodePosX + Parent->GetOutputPin()->LinkedTo.Num() * SiblingSpacing : 0;
		TGraphNode* Node = PlaceGraphNode<TGraphNode>(Graph, InstanceClass, FIntPoint(PosX, PosY));
		if (Parent)
		{
			Parent->GetOutputPin()->MakeLinkTo(Node->GetInputPin());
		}
		return Node;
	}

	UBehaviorTreeDecoratorGraphNode_Logic* FindLogicNode(const UEdGraph& LogicGraph, EDecoratorLogicMode::Type Mode)
	{
		for (UEdGraphNode* Node : LogicGraph.Nodes)
		{
			UBehaviorTreeDecoratorGraphNode_Logic* Logic = Cast<UBehaviorTreeDecoratorGraphNode_Logic>(Node);
			if (Logic && Logic->LogicMode == Mode)
			{
				return Logic;
			}
		}
		return nullptr;
	}

	float CooldownOf(const UObject* Instance)
	{
		const UBTDecorator_Cooldown* Cooldown = Cast<UBTDecorator_Cooldown>(Instance);
		return Cooldown ? Cooldown->CoolDownTime.GetValue(static_cast<const UBlackboardComponent*>(nullptr)) : -1.f;
	}

	FString LogicSummary(const UBehaviorTreeGraphNode_CompositeDecorator& Composite)
	{
		TArray<UBTDecorator*> Decorators;
		TArray<FBTDecoratorLogic> Operations;
		Composite.CollectDecoratorData(Decorators, Operations);
		FString Summary = FString::Printf(TEXT("logic nodes=%d decorators=%d ops=")
			, Composite.GetBoundGraph() ? Composite.GetBoundGraph()->Nodes.Num() : 0, Decorators.Num());
		for (const FBTDecoratorLogic& Op : Operations)
		{
			Summary += FString::Printf(TEXT("%d:%d,"), static_cast<int32>(Op.Operation), static_cast<int32>(Op.Number));
		}
		for (const UBTDecorator* Decorator : Decorators)
		{
			Summary += FString::Printf(TEXT(" %s(%.1f)"), *GetNameSafe(Decorator ? Decorator->GetClass() : nullptr), CooldownOf(Decorator));
		}
		return Summary;
	}

	// Class, subnode count and the settings the test sets, in one line.
	FString DescribeTreeNode(const UAIGraphNode& InNode)
	{
		const UBehaviorTreeGraphNode& Node = *CastChecked<UBehaviorTreeGraphNode>(&InNode);
		FString Line = FString::Printf(TEXT("%s instance=%s subnodes=%d decorators=%d services=%d"), *Node.GetClass()->GetName()
			, *GetNameSafe(Node.NodeInstance ? Node.NodeInstance->GetClass() : nullptr)
			, Node.SubNodes.Num(), Node.Decorators.Num(), Node.Services.Num());
		if (const UBTTask_Wait* Wait = Cast<UBTTask_Wait>(Node.NodeInstance))
		{
			Line += FString::Printf(TEXT(" wait=%.1f"), Wait->WaitTime.GetValue(static_cast<const UBlackboardComponent*>(nullptr)));
		}
		if (const UBTTask_RunBehavior* Run = Cast<UBTTask_RunBehavior>(Node.NodeInstance))
		{
			Line += FString::Printf(TEXT(" subtree=%s"), *GetNameSafe(Run->GetSubtreeAsset()));
		}
		if (const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(&Node))
		{
			Line += TEXT(" ") + LogicSummary(*Composite);
		}
		if (Node.NodeInstance && Node.NodeInstance->IsA<UBTDecorator_Cooldown>())
		{
			Line += FString::Printf(TEXT(" cooldown=%.1f"), CooldownOf(Node.NodeInstance));
		}
		Line += FString::Printf(TEXT(" links_in=%d links_out=%d"), Node.GetInputPin() ? Node.GetInputPin()->LinkedTo.Num() : 0
			, Node.GetOutputPin() ? Node.GetOutputPin()->LinkedTo.Num() : 0);
		return Line;
	}
}

/**
 * Toolkit parity for the AIGraph copy and paste extraction: the Behavior Tree editor's copy, paste, cut and duplicate commands carry
 * a branch with its decorators, services, subtree task and composite decorator the way they did before, with settings intact and new instances.
 * Every case builds its own tree and opens its own editor.
 * Logs one line per node per step so two runs can be diffed.
 * Needs the editor UI; a session without it fails each case rather than skipping it.
 * The clipboard is the engine's in-process buffer.
 */
BEGIN_DEFINE_SPEC(FBehaviorTreeEditorCopyPasteSpec, "System.AI.Editor.BehaviorTree.CopyPasteThroughToolkit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	/** Main-graph nodes below the root in the branch every case starts from: selector, wait task, run-behavior task, sequence, inner wait task. */
	static constexpr int32 BranchNodeCount = 5;
	/** Conditions wired into the composite decorator's And, one per And input pin; its compiled logic is the And plus one leaf per condition. */
	static constexpr int32 ConditionCount = 2;
	/**
	 * Settings the branch carries and every copy must keep: the wait task's time, the cooldown decorator's time,
	 * and the time of the composite decorator's second condition.
	 */
	static constexpr float WaitTaskTime = 7.f;
	static constexpr float CooldownDecoratorTime = 5.f;
	static constexpr float ConditionCooldownTime = 3.f;

	UBehaviorTree* Tree = nullptr;
	UBehaviorTree* Subtree = nullptr;
	TUniquePtr<UE::GameAIToolsTests::FScopedAssetEditor> OpenEditor;
	FBehaviorTreeEditor* Toolkit = nullptr;
	TSharedPtr<SGraphEditor> GraphEditor;
	UBehaviorTreeGraph* Graph = nullptr;
	UBehaviorTreeGraphNode_Root* Root = nullptr;
	UBehaviorTreeGraphNode_Composite* Selector = nullptr;
	UBehaviorTreeGraphNode_Task* WaitTask = nullptr;
	UBehaviorTreeGraphNode_SubtreeTask* RunTask = nullptr;
	UBehaviorTreeGraphNode_Composite* Sequence = nullptr;
	UBehaviorTreeGraphNode_Task* InnerTask = nullptr;
	UBehaviorTreeGraphNode_Decorator* Cooldown = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = nullptr;
	TArray<UBehaviorTreeDecoratorGraphNode_Decorator*> Conditions;
	TUniquePtr<UE::GameAIToolsTests::FToolkitCommandDriver> Driver;
	TUniquePtr<UE::GameAIToolsTests::FScopedClipboard> Clipboard;

	/**
	 * Builds the branch in a fresh transient tree, opens the tree's editor and empties the clipboard.
	 * False after failing the case when the editor shows no graph tab or the branch did not build.
	 */
	bool OpenBranchInEditor();

	/** Closes the editor and lets the trees go. */
	void CloseEditor();

END_DEFINE_SPEC(FBehaviorTreeEditorCopyPasteSpec)

bool FBehaviorTreeEditorCopyPasteSpec::OpenBranchInEditor()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;

	UPackage* Package = CreatePackage(TEXT("/Temp/BehaviorTreeEditorCopyPasteTest/Tree"));
	Package->SetFlags(RF_Transient);
	Tree = NewObject<UBehaviorTree>(Package, MakeUniqueObjectName(Package, UBehaviorTree::StaticClass(), TEXT("Tree"))
		, RF_Public | RF_Standalone | RF_Transactional);
	Subtree = NewObject<UBehaviorTree>(Package, MakeUniqueObjectName(Package, UBehaviorTree::StaticClass(), TEXT("Subtree"))
		, RF_Public | RF_Standalone | RF_Transactional);

	OpenEditor = MakeUnique<FScopedAssetEditor>(*Tree);
	IAssetEditorInstance* Instance = OpenEditor->GetInstance();
	if (!TestTrue(TEXT("The tree opened in the Behavior Tree editor"), Instance && Instance->GetEditorName() == TEXT("Behavior Tree")))
	{
		return false;
	}
	Toolkit = static_cast<FBehaviorTreeEditor*>(static_cast<IBehaviorTreeEditor*>(Instance));
	GraphEditor = FindGraphEditor(Toolkit, TEXT("Document"));
	if (!TestTrue(TEXT("The toolkit shows its graph tab"), GraphEditor.IsValid()))
	{
		return false;
	}
	Graph = Cast<UBehaviorTreeGraph>(Tree->BTGraph);
	if (!TestNotNull(TEXT("The toolkit created the graph"), Graph))
	{
		return false;
	}
	Root = FindFirstNode<UBehaviorTreeGraphNode_Root>(*Graph);
	if (!TestNotNull(TEXT("Root node"), Root))
	{
		return false;
	}

	// root -> selector -> [wait task (cooldown decorator, focus service), run-behavior task, sequence (composite decorator) -> wait task]
	Selector = SpawnNode<UBehaviorTreeGraphNode_Composite>(*Graph, UBTComposite_Selector::StaticClass(), Root, SelectorRowY);
	WaitTask = SpawnNode<UBehaviorTreeGraphNode_Task>(*Graph, UBTTask_Wait::StaticClass(), Selector, SelectorChildRowY);
	RunTask = SpawnNode<UBehaviorTreeGraphNode_SubtreeTask>(*Graph, UBTTask_RunBehavior::StaticClass(), Selector, SelectorChildRowY);
	Sequence = SpawnNode<UBehaviorTreeGraphNode_Composite>(*Graph, UBTComposite_Sequence::StaticClass(), Selector, SelectorChildRowY);
	InnerTask = SpawnNode<UBehaviorTreeGraphNode_Task>(*Graph, UBTTask_Wait::StaticClass(), Sequence, SequenceChildRowY);
	Cooldown = AttachSubnode<UBehaviorTreeGraphNode_Decorator>(*WaitTask, UBTDecorator_Cooldown::StaticClass());
	UBehaviorTreeGraphNode_Service* Focus = AttachSubnode<UBehaviorTreeGraphNode_Service>(*WaitTask, UBTService_DefaultFocus::StaticClass());
	Composite = AttachSubnode<UBehaviorTreeGraphNode_CompositeDecorator>(*Sequence, nullptr);
	if (!TestNotNull(TEXT("Wait instance"), Cast<UBTTask_Wait>(WaitTask->NodeInstance))
		|| !TestNotNull(TEXT("Cooldown instance"), Cast<UBTDecorator_Cooldown>(Cooldown->NodeInstance))
		|| !TestNotNull(TEXT("Focus instance"), Cast<UBTService_DefaultFocus>(Focus->NodeInstance))
		|| !TestNotNull(TEXT("Run behavior instance"), Cast<UBTTask_RunBehavior>(RunTask->NodeInstance))
		|| !TestNotNull(TEXT("Composite decorator logic graph"), Cast<UBehaviorTreeDecoratorGraph>(Composite->GetBoundGraph())))
	{
		return false;
	}
	CastChecked<UBTTask_Wait>(WaitTask->NodeInstance)->WaitTime = WaitTaskTime;
	CastChecked<UBTDecorator_Cooldown>(Cooldown->NodeInstance)->CoolDownTime = CooldownDecoratorTime;
	FObjectPropertyBase* SubtreeProperty = FindFProperty<FObjectPropertyBase>(UBTTask_RunBehavior::StaticClass(), TEXT("BehaviorAsset"));
	if (!TestNotNull(TEXT("BehaviorAsset property"), SubtreeProperty))
	{
		return false;
	}
	SubtreeProperty->SetObjectPropertyValue_InContainer(RunTask->NodeInstance, Subtree);

	// composite decorator: (cooldown AND cooldown) -> result
	UEdGraph* LogicGraph = Composite->GetBoundGraph();
	UBehaviorTreeDecoratorGraphNode_Logic* Sink = FindLogicNode(*LogicGraph, EDecoratorLogicMode::Sink);
	if (!TestNotNull(TEXT("Logic graph output node"), Sink))
	{
		return false;
	}
	UBehaviorTreeDecoratorGraphNode_Logic* And = NewObject<UBehaviorTreeDecoratorGraphNode_Logic>(LogicGraph, NAME_None, RF_Transactional);
	And->LogicMode = EDecoratorLogicMode::And;
	And->CreateNewGuid();
	LogicGraph->AddNode(And, /*bUserAction*/false, /*bSelectNewNode*/false);
	And->PostPlacedNewNode();
	And->AllocateDefaultPins();
	Conditions.Reset();
	for (int32 Index = 0; Index < ConditionCount; ++Index)
	{
		UBehaviorTreeDecoratorGraphNode_Decorator* Condition =
			PlaceGraphNode<UBehaviorTreeDecoratorGraphNode_Decorator>(*LogicGraph, UBTDecorator_Cooldown::StaticClass());
		TestTrue(TEXT("Condition feeds the And"), LogicGraph->GetSchema()->TryCreateConnection(Condition->GetOutputPin(), And->GetInputPin(Index)));
		Conditions.Add(Condition);
	}
	TestTrue(TEXT("And feeds the output"), LogicGraph->GetSchema()->TryCreateConnection(And->GetOutputPin(), Sink->GetInputPin()));
	if (!TestNotNull(TEXT("Condition instance"), Cast<UBTDecorator_Cooldown>(Conditions[1]->NodeInstance)))
	{
		return false;
	}
	CastChecked<UBTDecorator_Cooldown>(Conditions[1]->NodeInstance)->CoolDownTime = ConditionCooldownTime;
	Composite->OnInnerGraphChanged();
	Graph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags);

	const UBTCompositeNode* CompiledRoot = Tree->RootNode;
	if (!TestNotNull(TEXT("Compiled root"), CompiledRoot)
		|| !TestTrue(TEXT("Compiled root is the selector"), CompiledRoot->IsA<UBTComposite_Selector>())
		|| !TestEqual(TEXT("Compiled root has three children"), CompiledRoot->GetChildrenNum(), 3))
	{
		return false;
	}
	TestEqual(TEXT("Compiled composite decorator has every condition"), CompiledRoot->Children[2].Decorators.Num(), ConditionCount);
	TestEqual(TEXT("Compiled composite decorator has the And plus one leaf per condition"), CompiledRoot->Children[2].DecoratorOps.Num()
		, ConditionCount + 1);
	TestEqual(TEXT("The branch has its five nodes"), GetBranchNodes(*Graph).Num(), BranchNodeCount);

	Driver = MakeUnique<FToolkitCommandDriver>(*this, *Toolkit, GraphEditor.ToSharedRef(), *Graph, [this]()
	{
		return TArray<UAIGraphNode*>(GetBranchNodes(*Graph));
	}, &DescribeTreeNode);
	Driver->LogStep(TEXT("built"));
	Clipboard = MakeUnique<FScopedClipboard>(*this);
	return Clipboard->IsInProcess();
}

void FBehaviorTreeEditorCopyPasteSpec::CloseEditor()
{
	// the widget reference goes before the editor closes
	Driver.Reset();
	GraphEditor.Reset();
	Toolkit = nullptr;
	Clipboard.Reset();
	OpenEditor.Reset();
	for (UBehaviorTree* Asset : { Tree, Subtree })
	{
		if (Asset)
		{
			Asset->ClearFlags(RF_Standalone);
		}
	}
	Tree = nullptr;
	Subtree = nullptr;
	Graph = nullptr;
	Root = nullptr;
	Selector = nullptr;
	WaitTask = nullptr;
	RunTask = nullptr;
	Sequence = nullptr;
	InnerTask = nullptr;
	Cooldown = nullptr;
	Composite = nullptr;
	Conditions.Reset();
}

void FBehaviorTreeEditorCopyPasteSpec::Define()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;

	AfterEach([this]()
	{
		CloseEditor();
	});

	Describe(TEXT("Graph commands"), [this]()
	{
		It(TEXT("Copy and paste add an unlinked copy of the branch with its subnodes and settings on new instances"), [this]()
		{
			if (!OpenBranchInEditor())
			{
				return;
			}
			UEdGraph* LogicGraph = Composite->GetBoundGraph();
			const FString OriginalLogic = LogicSummary(*Composite);

			TArray<UEdGraphNode*> Selection;
			TArray<UClass*> SelectionOrder;
			for (UBehaviorTreeGraphNode* Node : GetBranchNodes(*Graph))
			{
				Selection.Add(Node);
				SelectionOrder.Add(Node->NodeInstance ? Node->NodeInstance->GetClass() : nullptr);
			}
			Driver->Copy(Selection);
			if (!TestTrue(TEXT("The copy reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->Paste(TEXT("pasted"));
			const TArray<UBehaviorTreeGraphNode*> Branch = GetBranchNodes(*Graph);
			if (!TestEqual(TEXT("Paste doubled the branch to ten nodes"), Branch.Num(), 2 * BranchNodeCount))
			{
				return;
			}
			const FGraphPanelSelectionSet& AfterPaste = GraphEditor->GetSelectedNodes();
			UBehaviorTreeGraphNode_Composite* PastedSelector = nullptr;
			UBehaviorTreeGraphNode_Task* PastedWait = nullptr;
			UBehaviorTreeGraphNode_SubtreeTask* PastedRun = nullptr;
			UBehaviorTreeGraphNode_Composite* PastedSequence = nullptr;
			int32 SelectedPasted = 0;
			for (UBehaviorTreeGraphNode* Node : Branch)
			{
				const bool bOriginal = Node == Selector || Node == WaitTask || Node == RunTask || Node == Sequence || Node == InnerTask;
				TestEqual(TEXT("Pasted nodes are selected and originals are not"), AfterPaste.Contains(Node), !bOriginal);
				if (bOriginal)
				{
					continue;
				}
				++SelectedPasted;
				if (Node->NodeInstance && Node->NodeInstance->IsA<UBTComposite_Selector>())
				{
					PastedSelector = Cast<UBehaviorTreeGraphNode_Composite>(Node);
				}
				else if (Node->NodeInstance && Node->NodeInstance->IsA<UBTComposite_Sequence>())
				{
					PastedSequence = Cast<UBehaviorTreeGraphNode_Composite>(Node);
				}
				else if (UBehaviorTreeGraphNode_SubtreeTask* Run = Cast<UBehaviorTreeGraphNode_SubtreeTask>(Node))
				{
					PastedRun = Run;
				}
				else if (Node->SubNodes.Num() > 0)
				{
					PastedWait = Cast<UBehaviorTreeGraphNode_Task>(Node);
				}
			}
			TestEqual(TEXT("Five pasted nodes"), SelectedPasted, BranchNodeCount);
			TArray<UClass*> PasteOrder;
			for (const UBehaviorTreeGraphNode* Node : Branch)
			{
				if (AfterPaste.Contains(Node))
				{
					PasteOrder.Add(Node->NodeInstance ? Node->NodeInstance->GetClass() : nullptr);
				}
			}
			TestEqual(TEXT("Pasted nodes keep the selection's order in the graph"), PasteOrder, SelectionOrder);
			if (!TestNotNull(TEXT("Pasted selector"), PastedSelector) || !TestNotNull(TEXT("Pasted wait task"), PastedWait)
				|| !TestNotNull(TEXT("Pasted run task"), PastedRun) || !TestNotNull(TEXT("Pasted sequence"), PastedSequence))
			{
				return;
			}
			if (TestEqual(TEXT("Root still has one child link"), Root->GetOutputPin()->LinkedTo.Num(), 1))
			{
				TestTrue(TEXT("Root still links to the original selector"), Root->GetOutputPin()->LinkedTo[0]->GetOwningNode() == Selector);
			}
			TestEqual(TEXT("Pasted selector is unlinked above"), PastedSelector->GetInputPin()->LinkedTo.Num(), 0);
			TestEqual(TEXT("Pasted selector keeps its three children"), PastedSelector->GetOutputPin()->LinkedTo.Num(), 3);
			if (TestEqual(TEXT("Pasted wait task has one parent link"), PastedWait->GetInputPin()->LinkedTo.Num(), 1))
			{
				TestTrue(TEXT("Pasted wait task hangs off the pasted selector")
					, PastedWait->GetInputPin()->LinkedTo[0]->GetOwningNode() == PastedSelector);
			}
			TestEqual(TEXT("Pasted sequence keeps its one child"), PastedSequence->GetOutputPin()->LinkedTo.Num(), 1);
			TestEqual(TEXT("Pasted wait task carries the decorator"), PastedWait->Decorators.Num(), 1);
			TestEqual(TEXT("Pasted wait task carries the service"), PastedWait->Services.Num(), 1);
			if (TestEqual(TEXT("Pasted wait task carries two subnodes"), PastedWait->SubNodes.Num(), 2))
			{
				for (UAIGraphNode* SubNode : PastedWait->SubNodes)
				{
					TestFalse(TEXT("Pasted subnodes are not in the selection"), AfterPaste.Contains(SubNode));
				}
				TestTrue(TEXT("Pasted first subnode points at the pasted owner"), PastedWait->SubNodes[0]->ParentNode == PastedWait);
				TestTrue(TEXT("Pasted second subnode points at the pasted owner"), PastedWait->SubNodes[1]->ParentNode == PastedWait);
			}
			const UBTTask_Wait* PastedWaitInstance = Cast<UBTTask_Wait>(PastedWait->NodeInstance);
			if (TestNotNull(TEXT("Pasted wait task has a wait instance"), PastedWaitInstance))
			{
				TestTrue(TEXT("Pasted wait instance is not the original's"), PastedWaitInstance != WaitTask->NodeInstance);
				TestTrue(TEXT("Pasted wait instance keeps the wait time")
					, FMath::IsNearlyEqual(PastedWaitInstance->WaitTime.GetValue(static_cast<const UBlackboardComponent*>(nullptr)), WaitTaskTime));
				TestTrue(TEXT("Pasted wait instance belongs to the tree"), PastedWaitInstance->GetOuter() == Tree);
			}
			const UObject* PastedCooldown = PastedWait->Decorators.Num() ? PastedWait->Decorators[0]->NodeInstance.Get() : nullptr;
			if (TestNotNull(TEXT("Pasted decorator has an instance"), PastedCooldown))
			{
				TestTrue(TEXT("Pasted decorator instance is not the original's"), PastedCooldown != Cooldown->NodeInstance);
				TestTrue(TEXT("Pasted decorator instance is a cooldown"), PastedCooldown->GetClass() == UBTDecorator_Cooldown::StaticClass());
				TestTrue(TEXT("Pasted decorator instance keeps the cooldown time")
					, FMath::IsNearlyEqual(CooldownOf(PastedCooldown), CooldownDecoratorTime));
				TestTrue(TEXT("Pasted decorator instance belongs to the tree"), PastedCooldown->GetOuter() == Tree);
			}
			const UBTTask_RunBehavior* PastedRunInstance = Cast<UBTTask_RunBehavior>(PastedRun->NodeInstance);
			if (TestNotNull(TEXT("Pasted run task has a run-behavior instance"), PastedRunInstance))
			{
				TestTrue(TEXT("Pasted run instance is not the original's"), PastedRunInstance != RunTask->NodeInstance);
				TestTrue(TEXT("Pasted run instance keeps the subtree"), PastedRunInstance->GetSubtreeAsset() == Subtree);
			}
			const UBehaviorTreeGraphNode_CompositeDecorator* PastedComposite = PastedSequence->Decorators.Num()
				? Cast<UBehaviorTreeGraphNode_CompositeDecorator>(PastedSequence->Decorators[0]) : nullptr;
			if (TestNotNull(TEXT("Pasted sequence carries the composite decorator"), PastedComposite))
			{
				TestNotNull(TEXT("Pasted composite decorator has a logic graph"), PastedComposite->GetBoundGraph());
				TestTrue(TEXT("Pasted composite decorator's logic graph is not the original's"), PastedComposite->GetBoundGraph() != LogicGraph);
				TestEqual(TEXT("Pasted composite decorator logic matches"), LogicSummary(*PastedComposite), OriginalLogic);
				TArray<UBTDecorator*> PastedConditions;
				TArray<FBTDecoratorLogic> PastedOps;
				PastedComposite->CollectDecoratorData(PastedConditions, PastedOps);
				if (TestEqual(TEXT("Pasted composite decorator has every condition"), PastedConditions.Num(), ConditionCount))
				{
					TestTrue(TEXT("Pasted first condition is not the original's"), PastedConditions[0] != Conditions[0]->NodeInstance);
					TestTrue(TEXT("Pasted second condition is not the original's"), PastedConditions[1] != Conditions[1]->NodeInstance);
					if (TestNotNull(TEXT("Pasted second condition is set"), PastedConditions[1]))
					{
						TestTrue(TEXT("Pasted second condition belongs to the tree"), PastedConditions[1]->GetOuter() == Tree);
					}
				}
			}
			Graph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags);
			if (TestNotNull(TEXT("The tree still compiles a root"), Tree->RootNode.Get()))
			{
				TestEqual(TEXT("Unlinked copy does not compile into the tree"), Tree->RootNode->GetChildrenNum(), 3);
			}
		});

		It(TEXT("Cut removes every node but the root and paste brings the branch back with its subnodes, unlinked"), [this]()
		{
			if (!OpenBranchInEditor())
			{
				return;
			}
			Driver->CutAll();
			TestEqual(TEXT("Cut removed the branch"), GetBranchNodes(*Graph).Num(), 0);
			TestTrue(TEXT("Root survives a cut"), Graph->Nodes.Contains(Root));
			TestEqual(TEXT("Root is unlinked after the cut"), Root->GetOutputPin()->LinkedTo.Num(), 0);
			if (!TestTrue(TEXT("The cut reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->Paste(TEXT("pasted after cut"));
			const TArray<UBehaviorTreeGraphNode*> Branch = GetBranchNodes(*Graph);
			TestEqual(TEXT("Paste after cut restores the five nodes"), Branch.Num(), BranchNodeCount);
			int32 WaitTasksWithSubnodes = 0;
			int32 CompositeDecorators = 0;
			for (const UBehaviorTreeGraphNode* Node : Branch)
			{
				WaitTasksWithSubnodes += Node->NodeInstance && Node->NodeInstance->IsA<UBTTask_Wait>() && Node->SubNodes.Num() == 2 ? 1 : 0;
				CompositeDecorators += Node->Decorators.Num() == 1 && Node->Decorators[0]->IsA<UBehaviorTreeGraphNode_CompositeDecorator>() ? 1 : 0;
			}
			TestEqual(TEXT("The pasted wait task keeps its decorator and service"), WaitTasksWithSubnodes, 1);
			TestEqual(TEXT("The pasted sequence keeps its composite decorator"), CompositeDecorators, 1);
			TestEqual(TEXT("Root stays unlinked after the paste"), Root->GetOutputPin()->LinkedTo.Num(), 0);
		});

		It(TEXT("Duplicate doubles the branch through the clipboard and leaves the original linked to the root"), [this]()
		{
			if (!OpenBranchInEditor())
			{
				return;
			}
			Driver->DuplicateAll();
			TestTrue(TEXT("The duplicate went through the clipboard"), FScopedClipboard::HoldsCopiedNodes());
			TestEqual(TEXT("Duplicate doubles the branch to ten nodes"), GetBranchNodes(*Graph).Num(), 2 * BranchNodeCount);
			if (TestEqual(TEXT("Root still has one child link"), Root->GetOutputPin()->LinkedTo.Num(), 1))
			{
				TestTrue(TEXT("Root still links to the original selector"), Root->GetOutputPin()->LinkedTo[0]->GetOwningNode() == Selector);
			}
		});

		It(TEXT("A lone decorator pastes onto the single selected node and onto neither of two selected nodes"), [this]()
		{
			if (!OpenBranchInEditor())
			{
				return;
			}
			TestEqual(TEXT("The run task starts without subnodes"), RunTask->SubNodes.Num(), 0);
			TestEqual(TEXT("The inner task starts without subnodes"), InnerTask->SubNodes.Num(), 0);
			Driver->Copy({ Cooldown });
			if (!TestTrue(TEXT("The copy reached the clipboard"), FScopedClipboard::HoldsCopiedNodes()))
			{
				return;
			}
			Driver->PasteOnto({ RunTask }, TEXT("pasted lone decorator"));
			if (TestEqual(TEXT("A lone decorator pastes onto the selected node"), RunTask->Decorators.Num(), 1))
			{
				const UObject* PastedCooldown = RunTask->Decorators[0]->NodeInstance.Get();
				TestTrue(TEXT("The pasted decorator instance is not the original's"), PastedCooldown != Cooldown->NodeInstance);
				TestTrue(TEXT("The pasted decorator keeps the cooldown time")
					, FMath::IsNearlyEqual(CooldownOf(PastedCooldown), CooldownDecoratorTime));
			}
			TestEqual(TEXT("No node was added by the subnode paste"), GetBranchNodes(*Graph).Num(), BranchNodeCount);
			Driver->PasteOnto({ RunTask, InnerTask }, TEXT("pasted lone decorator, two selected"));
			TestEqual(TEXT("With two nodes selected the lone decorator attaches to neither (first)"), RunTask->SubNodes.Num(), 1);
			TestEqual(TEXT("With two nodes selected the lone decorator attaches to neither (second)"), InnerTask->SubNodes.Num(), 0);
			TestEqual(TEXT("And no node was added"), GetBranchNodes(*Graph).Num(), BranchNodeCount);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
