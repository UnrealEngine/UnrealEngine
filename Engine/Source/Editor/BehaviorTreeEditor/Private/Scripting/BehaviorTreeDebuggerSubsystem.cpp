// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/BehaviorTreeDebuggerSubsystem.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTreeDebugger.h"
#include "BehaviorTreeEditor.h"
#include "BehaviorTreeEditorCommands.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_CompositeDecorator.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BehaviorTreeGraphNode_Service.h"
#include "Containers/Set.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Commands/UICommandList.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GraphEditor.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Scripting/BehaviorTreeInspectionSubsystem.h"
#include "Scripting/BehaviorTreeScriptingPrivate.h"
#include "Templates/Function.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BehaviorTreeDebuggerSubsystem)

static_assert(INDEX_NONE == FBehaviorTreeExecutionStep::InvalidExecutionId
	, "the debugger script structs default their step ids to INDEX_NONE for FBehaviorTreeExecutionStep::InvalidExecutionId");

// the editor's debugger, whose GetMatchingInstances fills the instance dropdown; the editor keeps it private
UE_DEFINE_PRIVATE_MEMBER_PTR(TSharedPtr<FBehaviorTreeDebugger>, GBehaviorTreeEditorDebuggerPtr, FBehaviorTreeEditor, Debugger);

namespace UE::BehaviorTreeDebuggerScripting::Private
{
	using UE::BehaviorTreeScripting::Private::Raise;

	enum class EBreakpointEdit : uint8
	{
		Add,
		Remove,
		Enable,
		Disable,
	};

	bool HasPlaySession()
	{
		return GEditor && GEditor->PlayWorld;
	}

	// the static is vacuously true with no game world, hence the session check; every PIE game world counts, as for CanStep*
	bool IsPaused()
	{
		return HasPlaySession() && FBehaviorTreeDebugger::IsPlaySessionPaused();
	}

	FBehaviorTreeEditor* GetEditor(UBehaviorTree* Tree)
	{
		if (!Tree)
		{
			Raise(TEXT("BehaviorTree is null."));
			return nullptr;
		}
		return UE::BehaviorTreeEditing::Private::GetOpenEditor(Tree);
	}

	// the open editor's main graph; the editor creates one when it opens
	UBehaviorTreeGraph* GetMainGraph(UBehaviorTree& Tree)
	{
		UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(Tree.BTGraph);
		if (!Graph)
		{
			Raise(FString::Printf(TEXT("%s has no Behavior Tree editor graph."), *Tree.GetName()));
		}
		return Graph;
	}

	// the editor of Node's tree, raising for a null node, one outside a tree's main graph or removed from it, and a closed editor
	FBehaviorTreeEditor* GetNodeEditor(UBehaviorTreeGraphNode* Node)
	{
		if (!Node)
		{
			Raise(TEXT("Node is null."));
			return nullptr;
		}
		UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(Node->GetOuter());
		UBehaviorTree* Tree = Graph ? Cast<UBehaviorTree>(Graph->GetOuter()) : nullptr;
		if (!Tree || Tree->BTGraph != Graph || !UE::BehaviorTreeEditing::Private::IsLiveMainGraphNode(*Graph, *Node))
		{
			Raise(FString::Printf(TEXT("%s is not a live node of a Behavior Tree's main graph; it was removed or belongs to another graph.")
				, *Node->GetName()));
			return nullptr;
		}
		return UE::BehaviorTreeEditing::Private::GetOpenEditor(Tree);
	}

	UBehaviorTreeGraphNode_Root* FindRootNode(const UBehaviorTreeGraph& Graph)
	{
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (UBehaviorTreeGraphNode_Root* Root = Cast<UBehaviorTreeGraphNode_Root>(Node))
			{
				return Root;
			}
		}
		return nullptr;
	}

	// the node linked under the root node's pin
	UBehaviorTreeGraphNode* FindRootComposite(const UBehaviorTreeGraph& Graph)
	{
		const UBehaviorTreeGraphNode_Root* Root = FindRootNode(Graph);
		const UEdGraphPin* RootOut = Root && Root->Pins.Num() > 0 ? Root->Pins[0] : nullptr;
		if (!RootOut || RootOut->LinkedTo.Num() == 0 || !RootOut->LinkedTo[0])
		{
			return nullptr;
		}
		return Cast<UBehaviorTreeGraphNode>(RootOut->LinkedTo[0]->GetOwningNode());
	}

	void VisitLinkedNodes(UBehaviorTreeGraphNode& Node, TSet<const UBehaviorTreeGraphNode*>& Visited
		, TFunctionRef<void(UBehaviorTreeGraphNode&)> Visit)
	{
		for (const UEdGraphPin* Pin : Node.Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Output)
			{
				continue;
			}
			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				UBehaviorTreeGraphNode* LinkedNode = Linked ? Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode()) : nullptr;
				if (!LinkedNode || Visited.Contains(LinkedNode))
				{
					continue;
				}
				Visited.Add(LinkedNode);
				if (Cast<UBTNode>(LinkedNode->NodeInstance))
				{
					Visit(*LinkedNode);
				}
				for (UBehaviorTreeGraphNode* Decorator : LinkedNode->Decorators)
				{
					const UBehaviorTreeGraphNode_Decorator* Plain = Cast<UBehaviorTreeGraphNode_Decorator>(Decorator);
					if ((Plain && Cast<UBTNode>(Plain->NodeInstance)) || Cast<UBehaviorTreeGraphNode_CompositeDecorator>(Decorator))
					{
						Visit(*Decorator);
					}
				}
				for (UBehaviorTreeGraphNode* Service : LinkedNode->Services)
				{
					if (Cast<UBehaviorTreeGraphNode_Service>(Service) && Cast<UBTNode>(Service->NodeInstance))
					{
						Visit(*Service);
					}
				}
				VisitLinkedNodes(*LinkedNode, Visited, Visit);
			}
		}
	}

	// the nodes FBehaviorTreeDebugger::UpdateAssetFlags marks, in its order: the root, then depth first each linked node with a node
	// instance, its decorators and its services; unlinked nodes keep stale marks and are not visited
	void ForEachDebuggedNode(const UBehaviorTreeGraph& Graph, TFunctionRef<void(UBehaviorTreeGraphNode&)> Visit)
	{
		UBehaviorTreeGraphNode_Root* Root = FindRootNode(Graph);
		if (!Root)
		{
			return;
		}
		Visit(*Root);
		TSet<const UBehaviorTreeGraphNode*> Visited;
		Visited.Add(Root);
		VisitLinkedNodes(*Root, Visited, Visit);
	}

	bool IsActive(const UBehaviorTreeGraphNode& Node)
	{
		return Node.bDebuggerMarkCurrentlyActive || Node.bDebuggerMarkPreviouslyActive;
	}

	// the debugger stamps every node it marks with the shown step's id, and the root composite on every refresh
	int32 GetShownStepId(const UBehaviorTreeGraph& Graph)
	{
		const UBehaviorTreeGraphNode* RootComposite = FindRootComposite(Graph);
		return RootComposite ? RootComposite->DebuggerUpdateCounter : FBehaviorTreeExecutionStep::InvalidExecutionId;
	}

	int32 GetExecutionIndex(const UBehaviorTreeGraphNode& Node)
	{
		if (Node.IsA<UBehaviorTreeGraphNode_Root>())
		{
			return INDEX_NONE;
		}
		if (const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(&Node))
		{
			return Composite->FirstExecutionIndex;
		}
		const UBTNode* Instance = Cast<UBTNode>(Node.NodeInstance);
		return Instance ? Instance->GetExecutionIndex() : INDEX_NONE;
	}

	FBehaviorTreeEditor* GetBreakpointNodeEditor(UBehaviorTreeGraphNode* Node)
	{
		FBehaviorTreeEditor* Editor = GetNodeEditor(Node);
		if (!Editor)
		{
			return nullptr;
		}
		if (!Node->CanPlaceBreakpoints())
		{
			Raise(FString::Printf(TEXT("%s cannot hold a breakpoint; only tasks and composites can."), *Node->GetName()));
			return nullptr;
		}
		return Editor;
	}

	void RunEditorBreakpointCommand(FBehaviorTreeEditor& Editor, EBreakpointEdit Edit)
	{
		switch (Edit)
		{
		case EBreakpointEdit::Add:
			Editor.OnAddBreakpoint();
			break;
		case EBreakpointEdit::Remove:
			Editor.OnRemoveBreakpoint();
			break;
		case EBreakpointEdit::Enable:
			Editor.OnEnableBreakpoint();
			break;
		case EBreakpointEdit::Disable:
			Editor.OnDisableBreakpoint();
			break;
		default:
			checkNoEntry();
			break;
		}
	}

	// outside PIE: the flag writes of FBehaviorTreeEditor::OnAddBreakpoint and its siblings (BehaviorTreeEditor.cpp), whose debugger call
	// is a no-op then; the debugger collects the enabled breakpoints when the session starts;
	// during PIE: the debugger must be told and only those commands reach it, so they run on the node selected for the purpose
	void ApplyBreakpointEdit(FBehaviorTreeEditor& Editor, UBehaviorTreeGraphNode& Node, EBreakpointEdit Edit)
	{
		if (!Editor.IsDebuggerReady())
		{
			switch (Edit)
			{
			case EBreakpointEdit::Add:
				Node.bHasBreakpoint = true;
				Node.bIsBreakpointEnabled = true;
				break;
			case EBreakpointEdit::Remove:
				Node.bHasBreakpoint = false;
				Node.bIsBreakpointEnabled = false;
				break;
			case EBreakpointEdit::Enable:
				Node.bIsBreakpointEnabled = true;
				break;
			case EBreakpointEdit::Disable:
				Node.bIsBreakpointEnabled = false;
				break;
			default:
				checkNoEntry();
				break;
			}
			return;
		}

		TArray<UEdGraphNode*> PreviousSelection;
		for (UObject* Selected : Editor.GetSelectedNodes())
		{
			if (UEdGraphNode* SelectedNode = Cast<UEdGraphNode>(Selected))
			{
				PreviousSelection.Add(SelectedNode);
			}
		}

		UEdGraphNode* Target = &Node;
		Editor.SelectNodes(MakeArrayView(&Target, 1));
		// the commands act on every selected node, so they run only when the selection is exactly the target
		const FGraphPanelSelectionSet Selection = Editor.GetSelectedNodes();
		const bool bSelected = Selection.Num() == 1 && Selection.Contains(Target);
		if (bSelected)
		{
			RunEditorBreakpointCommand(Editor, Edit);
		}

		// SelectNodes ignores an empty list, so an empty previous selection is restored by clearing the focused graph's
		if (PreviousSelection.Num() > 0)
		{
			Editor.SelectNodes(PreviousSelection);
		}
		else if (const TSharedPtr<SGraphEditor> Focused = Editor.GetFocusedGraphPtr().Pin())
		{
			Focused->ClearSelectionSet();
		}

		if (!bSelected)
		{
			Raise(FString::Printf(TEXT("%s could not be selected in its Behavior Tree editor, so the editor's breakpoint command did not run.")
				, *Node.GetName()));
		}
	}

	// copy of the play world pick in FBehaviorTreeDebugger::FindMatchingTreeInstance (BehaviorTreeDebugger.cpp), a private member:
	// the dedicated server's PIE world when there is one, else the first PIE world
	UWorld* FindDebuggedPlayWorld()
	{
		if (!GEditor)
		{
			return nullptr;
		}
		UWorld* PlayWorld = nullptr;
		for (const FWorldContext& PieContext : GEditor->GetWorldContexts())
		{
			if (PieContext.WorldType == EWorldType::PIE && PieContext.World() != nullptr)
			{
				if (PieContext.RunAsDedicated)
				{
					PlayWorld = PieContext.World();
					break;
				}
				else if (!PlayWorld)
				{
					PlayWorld = PieContext.World();
				}
			}
		}
		return PlayWorld;
	}

	TArray<UBehaviorTreeComponent*> ListRunningInstances(UBehaviorTree& Tree)
	{
		UWorld* World = FindDebuggedPlayWorld();
		return World ? UBehaviorTreeInspectionSubsystem::GetRunningComponents(World, &Tree) : TArray<UBehaviorTreeComponent*>();
	}

	// the debugger keeps the instances it saw after the session ends, until they are collected
	TArray<UBehaviorTreeComponent*> ListDebuggableInstances(const FBehaviorTreeEditor& Editor)
	{
		TArray<UBehaviorTreeComponent*> Instances;
		const TSharedPtr<FBehaviorTreeDebugger>& Debugger = Editor.*GBehaviorTreeEditorDebuggerPtr;
		if (Debugger.IsValid() && HasPlaySession())
		{
			Debugger->GetMatchingInstances(Instances);
		}
		return Instances;
	}

	// copy of FBehaviorTreeDebugger::DescribeInstance (BehaviorTreeDebugger.cpp), the text the editor names its debugged instance by
	FString DescribeInstance(const UBehaviorTreeComponent& Instance)
	{
		FString ActorDesc;
		if (const AActor* Owner = Instance.GetOwner())
		{
			const AController* TestController = Cast<AController>(Owner);
			ActorDesc = TestController ? TestController->GetName() : Owner->GetActorLabel();
		}
		return ActorDesc;
	}

	FString DescribeInstances(TConstArrayView<UBehaviorTreeComponent*> Instances)
	{
		if (Instances.Num() == 0)
		{
			return TEXT("none");
		}
		TArray<FString> Names;
		for (const UBehaviorTreeComponent* Instance : Instances)
		{
			Names.Add(FString::Printf(TEXT("'%s' (%s)"), *DescribeInstance(*Instance), *Instance->GetPathName()));
		}
		return FString::Join(Names, TEXT(", "));
	}

	void AddBlackboardValues(const FBehaviorTreeEditor& Editor, FBehaviorTreeDebuggerStep& Step)
	{
		TArray<const UBlackboardData*> Chain;
		for (const UBlackboardData* Blackboard = Editor.GetBlackboardData()
			; Blackboard && !Chain.Contains(Blackboard)
			; Blackboard = Blackboard->Parent)
		{
			Chain.Insert(Blackboard, 0);
		}
		TSet<FName> Seen;
		for (const UBlackboardData* Blackboard : Chain)
		{
			for (const FBlackboardEntry& Entry : Blackboard->GetKeys())
			{
				bool bAlreadySeen = false;
				Seen.Add(Entry.EntryName, &bAlreadySeen);
				if (bAlreadySeen)
				{
					continue;
				}
				FBlackboardValueDescription& Saved = Step.SavedBlackboardValues.AddDefaulted_GetRef();
				Saved.Key = Entry.EntryName;
				Saved.Value = Editor.HandleGetDebugKeyValue(Entry.EntryName, /*bUseCurrentState*/false).ToString();
				FBlackboardValueDescription& Current = Step.CurrentBlackboardValues.AddDefaulted_GetRef();
				Current.Key = Entry.EntryName;
				Current.Value = Editor.HandleGetDebugKeyValue(Entry.EntryName, /*bUseCurrentState*/true).ToString();
			}
		}
	}

	void RunStepCommand(UBehaviorTree* Tree, TSharedPtr<FUICommandInfo> FBTDebuggerCommands::* Command, const TCHAR* What)
	{
		FBehaviorTreeEditor* Editor = GetEditor(Tree);
		if (!Editor)
		{
			return;
		}
		if (!HasPlaySession())
		{
			Raise(FString::Printf(TEXT("%s: there is no Play In Editor session."), What));
			return;
		}
		if (!IsPaused())
		{
			Raise(FString::Printf(TEXT("%s: the Play In Editor session is not paused; pause it or wait for a breakpoint first."), What));
			return;
		}
		TSharedPtr<FUICommandInfo> Info;
		if (FBTDebuggerCommands::IsRegistered())
		{
			Info = FBTDebuggerCommands::Get().*Command;
		}
		// the command runs the debugger's step after its CanStep* check, as the toolbar button does
		if (!Info.IsValid() || !Editor->GetToolkitCommands()->TryExecuteAction(Info.ToSharedRef()))
		{
			Raise(FString::Printf(TEXT("%s: no step available in that direction for %s (or no instance is debugged)."), What, *Tree->GetName()));
		}
	}
} // namespace UE::BehaviorTreeDebuggerScripting::Private

void UBehaviorTreeDebuggerSubsystem::AddBreakpoint(UBehaviorTreeGraphNode* Node)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeEditor* Editor = GetBreakpointNodeEditor(Node);
	if (!Editor)
	{
		return;
	}
	const UBTNode* Instance = Cast<UBTNode>(Node->NodeInstance);
	if (!Instance)
	{
		Raise(FString::Printf(TEXT("%s has no node instance (its class is missing), so it has no execution index to break on."), *Node->GetName()));
		return;
	}
	if (Node->bHasBreakpoint)
	{
		return;
	}
	ApplyBreakpointEdit(*Editor, *Node, EBreakpointEdit::Add);
}

void UBehaviorTreeDebuggerSubsystem::RemoveBreakpoint(UBehaviorTreeGraphNode* Node)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeEditor* Editor = GetBreakpointNodeEditor(Node);
	if (!Editor)
	{
		return;
	}
	if (!Node->bHasBreakpoint)
	{
		Raise(FString::Printf(TEXT("%s has no breakpoint."), *Node->GetName()));
		return;
	}
	ApplyBreakpointEdit(*Editor, *Node, EBreakpointEdit::Remove);
}

void UBehaviorTreeDebuggerSubsystem::SetBreakpointEnabled(UBehaviorTreeGraphNode* Node, bool bEnabled)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeEditor* Editor = GetBreakpointNodeEditor(Node);
	if (!Editor)
	{
		return;
	}
	if (!Node->bHasBreakpoint)
	{
		Raise(FString::Printf(TEXT("%s has no breakpoint."), *Node->GetName()));
		return;
	}
	if (static_cast<bool>(Node->bIsBreakpointEnabled) == bEnabled)
	{
		return;
	}
	ApplyBreakpointEdit(*Editor, *Node, bEnabled ? EBreakpointEdit::Enable : EBreakpointEdit::Disable);
}

TArray<FBehaviorTreeBreakpoint> UBehaviorTreeDebuggerSubsystem::GetBreakpoints(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	TArray<FBehaviorTreeBreakpoint> Breakpoints;
	const UBehaviorTreeGraph* Graph = GetEditor(BehaviorTree) ? GetMainGraph(*BehaviorTree) : nullptr;
	if (!Graph)
	{
		return Breakpoints;
	}
	for (UEdGraphNode* GraphNode : Graph->Nodes)
	{
		UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(GraphNode);
		if (Node && Node->bHasBreakpoint)
		{
			FBehaviorTreeBreakpoint& Breakpoint = Breakpoints.AddDefaulted_GetRef();
			Breakpoint.Node = Node;
			Breakpoint.bEnabled = Node->bIsBreakpointEnabled;
		}
	}
	return Breakpoints;
}

TArray<UBehaviorTreeComponent*> UBehaviorTreeDebuggerSubsystem::GetDebuggableInstances(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeEditor* Editor = GetEditor(BehaviorTree);
	return Editor ? ListDebuggableInstances(*Editor) : TArray<UBehaviorTreeComponent*>();
}

void UBehaviorTreeDebuggerSubsystem::SetDebuggedInstance(UBehaviorTree* BehaviorTree, UBehaviorTreeComponent* Instance)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeEditor* Editor = GetEditor(BehaviorTree);
	if (!Editor)
	{
		return;
	}
	if (!Instance)
	{
		Raise(TEXT("Instance is null."));
		return;
	}
	if (!HasPlaySession())
	{
		Raise(TEXT("There is no Play In Editor session; an instance can be debugged only while one runs."));
		return;
	}
	const TArray<UBehaviorTreeComponent*> Debuggable = ListDebuggableInstances(*Editor);
	if (!Debuggable.Contains(Instance))
	{
		Raise(FString::Printf(TEXT("%s is not in the instance dropdown of %s; debuggable instances: %s.")
			, *Instance->GetPathName(), *BehaviorTree->GetName(), *DescribeInstances(Debuggable)));
		return;
	}
	Editor->OnDebuggerActorSelected(Instance);
}

UBehaviorTreeComponent* UBehaviorTreeDebuggerSubsystem::GetDebuggedInstance(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	const FBehaviorTreeEditor* Editor = GetEditor(BehaviorTree);
	// the debugger keeps its last instance after the session ends, until that instance is collected
	if (!Editor || !HasPlaySession())
	{
		return nullptr;
	}
	const FString Shown = Editor->GetDebuggerActorDesc().ToString();
	// the text FBehaviorTreeDebugger::GetDebuggedInstanceDesc shows when no instance is bound
	if (Shown == NSLOCTEXT("BlueprintEditor", "DebugActorNothingSelected", "No debug object selected").ToString())
	{
		return nullptr;
	}
	TArray<UBehaviorTreeComponent*> Matches = ListRunningInstances(*BehaviorTree);
	// the dropdown can also list instances of another Play In Editor world
	for (UBehaviorTreeComponent* Debuggable : ListDebuggableInstances(*Editor))
	{
		Matches.AddUnique(Debuggable);
	}
	Matches.RemoveAll([&Shown](const UBehaviorTreeComponent* Candidate)
	{
		return DescribeInstance(*Candidate) != Shown;
	});
	if (Matches.Num() == 1)
	{
		return Matches[0];
	}
	if (Matches.Num() == 0)
	{
		Raise(FString::Printf(TEXT("The editor of %s debugs '%s', which is not among the instances running the tree now.")
			, *BehaviorTree->GetName(), *Shown));
		return nullptr;
	}
	Raise(FString::Printf(TEXT("The editor of %s debugs '%s', a name several instances running the tree carry: %s.")
		, *BehaviorTree->GetName(), *Shown, *DescribeInstances(Matches)));
	return nullptr;
}

void UBehaviorTreeDebuggerSubsystem::PausePlaySession()
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	if (!HasPlaySession())
	{
		Raise(TEXT("There is no Play In Editor session to pause."));
		return;
	}
	// a second pause would broadcast the pause event again
	if (!IsPaused())
	{
		FBehaviorTreeDebugger::PausePlaySession();
	}
}

void UBehaviorTreeDebuggerSubsystem::ResumePlaySession()
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	if (!HasPlaySession())
	{
		Raise(TEXT("There is no Play In Editor session to resume."));
		return;
	}
	if (IsPaused())
	{
		FBehaviorTreeDebugger::ResumePlaySession();
	}
}

bool UBehaviorTreeDebuggerSubsystem::IsPlaySessionPaused()
{
	return UE::BehaviorTreeDebuggerScripting::Private::IsPaused();
}

FBehaviorTreeBreakpointHit UBehaviorTreeDebuggerSubsystem::GetBreakpointHit(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeBreakpointHit Hit;
	const UBehaviorTreeGraph* Graph = GetEditor(BehaviorTree) ? GetMainGraph(*BehaviorTree) : nullptr;
	if (!Graph || !IsPaused())
	{
		return Hit;
	}
	UBehaviorTreeGraphNode* Trigger = nullptr;
	TArray<TObjectPtr<UBehaviorTreeGraphNode>> ActiveNodes;
	ForEachDebuggedNode(*Graph, [&Trigger, &ActiveNodes](UBehaviorTreeGraphNode& Node)
	{
		if (IsActive(Node))
		{
			ActiveNodes.Add(&Node);
		}
		if (Node.bDebuggerMarkBreakpointTrigger && !Trigger)
		{
			Trigger = &Node;
		}
	});
	// stepping through history keeps the debugger's stopped-on index, so the arrow alone also marks the node on other steps
	if (!Trigger || !IsActive(*Trigger))
	{
		return Hit;
	}
	Hit.bHit = true;
	Hit.Node = Trigger;
	Hit.ActiveNodes = MoveTemp(ActiveNodes);
	Hit.StepId = GetShownStepId(*Graph);
	return Hit;
}

FBehaviorTreeDebuggerStep UBehaviorTreeDebuggerSubsystem::GetShownStep(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeDebuggerScripting::Private;
	FBehaviorTreeDebuggerStep Step;
	const FBehaviorTreeEditor* Editor = GetEditor(BehaviorTree);
	const UBehaviorTreeGraph* Graph = Editor ? GetMainGraph(*BehaviorTree) : nullptr;
	if (!Graph)
	{
		return Step;
	}
	Step.StepId = GetShownStepId(*Graph);
	ForEachDebuggedNode(*Graph, [&Step](UBehaviorTreeGraphNode& Node)
	{
		const bool bActive = IsActive(Node);
		if (!bActive && !Node.bDebuggerMarkSearchSucceeded && !Node.bDebuggerMarkSearchFailed && !Node.bDebuggerMarkSearchTrigger
			&& !Node.bDebuggerMarkSearchFailedTrigger && !Node.bDebuggerMarkBreakpointTrigger && Node.DebuggerRuntimeDescription.IsEmpty())
		{
			return;
		}
		FBehaviorTreeDebuggerNodeState& State = Step.Nodes.AddDefaulted_GetRef();
		State.Node = &Node;
		State.ExecutionIndex = GetExecutionIndex(Node);
		State.bActive = bActive;
		State.bSearchPassed = Node.bDebuggerMarkSearchSucceeded;
		State.bSearchFailed = Node.bDebuggerMarkSearchFailed;
		State.SearchPathIndex = Node.DebuggerSearchPathIndex;
		State.bSearchTrigger = Node.bDebuggerMarkSearchTrigger;
		State.bDiscardedSearchTrigger = Node.bDebuggerMarkSearchFailedTrigger;
		State.bBreakpointTrigger = Node.bDebuggerMarkBreakpointTrigger;
		State.RuntimeDescription = Node.DebuggerRuntimeDescription;
	});
	// with no step shown the editor's handlers answer empty values and a stale saved time stamp
	if (Step.StepId == FBehaviorTreeExecutionStep::InvalidExecutionId)
	{
		return Step;
	}
	Step.bShowingCurrentState = Editor->HandleGetDisplayCurrentState();
	Step.TimeStamp = Editor->HandleGetDebugTimeStamp(/*bUseCurrentState*/false);
	Step.CurrentTimeStamp = Editor->HandleGetDebugTimeStamp(/*bUseCurrentState*/true);
	AddBlackboardValues(*Editor, Step);
	return Step;
}

void UBehaviorTreeDebuggerSubsystem::StepBackInto(UBehaviorTree* BehaviorTree)
{
	UE::BehaviorTreeDebuggerScripting::Private::RunStepCommand(BehaviorTree, &FBTDebuggerCommands::BackInto, TEXT("StepBackInto"));
}

void UBehaviorTreeDebuggerSubsystem::StepBackOver(UBehaviorTree* BehaviorTree)
{
	UE::BehaviorTreeDebuggerScripting::Private::RunStepCommand(BehaviorTree, &FBTDebuggerCommands::BackOver, TEXT("StepBackOver"));
}

void UBehaviorTreeDebuggerSubsystem::StepForwardInto(UBehaviorTree* BehaviorTree)
{
	UE::BehaviorTreeDebuggerScripting::Private::RunStepCommand(BehaviorTree, &FBTDebuggerCommands::ForwardInto, TEXT("StepForwardInto"));
}

void UBehaviorTreeDebuggerSubsystem::StepForwardOver(UBehaviorTree* BehaviorTree)
{
	UE::BehaviorTreeDebuggerScripting::Private::RunStepCommand(BehaviorTree, &FBTDebuggerCommands::ForwardOver, TEXT("StepForwardOver"));
}

void UBehaviorTreeDebuggerSubsystem::StepOut(UBehaviorTree* BehaviorTree)
{
	UE::BehaviorTreeDebuggerScripting::Private::RunStepCommand(BehaviorTree, &FBTDebuggerCommands::StepOut, TEXT("StepOut"));
}
