// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/BehaviorTreeEditingSubsystem.h"

#include "AIGraphNode.h"
#include "AIGraphTypes.h"
#include "AIGraphUtils.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "AssetScriptingUtils.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTree/Composites/BTComposite_SimpleParallel.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "BehaviorTree/ValueOrBBKey.h"
#include "BehaviorTreeDebugger.h"
#include "BehaviorTreeDecoratorGraph.h"
#include "BehaviorTreeDecoratorGraphNode.h"
#include "BehaviorTreeDecoratorGraphNode_Decorator.h"
#include "BehaviorTreeDecoratorGraphNode_Logic.h"
#include "BehaviorTreeEditor.h"
#include "BehaviorTreeEditorModule.h"
#include "BehaviorTreeEditorTypes.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_Composite.h"
#include "BehaviorTreeGraphNode_CompositeDecorator.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BehaviorTreeGraphNode_Service.h"
#include "BehaviorTreeGraphNode_SimpleParallel.h"
#include "BehaviorTreeGraphNode_SubtreeTask.h"
#include "BehaviorTreeGraphNode_Task.h"
#include "ContentBrowserDataSubsystem.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_BehaviorTree.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IContentBrowserDataModule.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Preferences/UnrealEdOptions.h"
#include "ScopedTransaction.h"
#include "Scripting/BehaviorTreeGraphScriptingUtils.h"
#include "Scripting/BehaviorTreeGraphScriptingUtilsPrivate.h"
#include "Scripting/BehaviorTreeGraphSearch.h"
#include "Scripting/BehaviorTreeScriptingPrivate.h"
#include "SourceCodeNavigation.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UnrealEdGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BehaviorTreeEditingSubsystem)

#define LOCTEXT_NAMESPACE "BehaviorTreeEditingSubsystem"

static_assert(static_cast<int32>(EBehaviorTreeDecoratorLogicOperation::Invalid) == EBTDecoratorLogic::Invalid
	&& static_cast<int32>(EBehaviorTreeDecoratorLogicOperation::Test) == EBTDecoratorLogic::Test
	&& static_cast<int32>(EBehaviorTreeDecoratorLogicOperation::And) == EBTDecoratorLogic::And
	&& static_cast<int32>(EBehaviorTreeDecoratorLogicOperation::Or) == EBTDecoratorLogic::Or
	&& static_cast<int32>(EBehaviorTreeDecoratorLogicOperation::Not) == EBTDecoratorLogic::Not
	, "EBehaviorTreeDecoratorLogicOperation mirrors EBTDecoratorLogic value for value");

namespace UE::BehaviorTreeEditing::Private
{
	constexpr int32 ChildXSpacing = 400;
	constexpr int32 ChildYSpacing = 200;
	/** Below this gap between neighbours a midpoint would repeat an existing X. */
	constexpr int32 MinSiblingXGap = 2;

	using UE::BehaviorTreeScripting::Private::Raise;

	FString NodeLabel(const UEdGraphNode* Node)
	{
		if (const UAIGraphNode* AINode = Cast<UAIGraphNode>(Node))
		{
			if (AINode->NodeInstance)
			{
				return AINode->NodeInstance->GetClass()->GetName();
			}
		}
		return Node ? Node->GetClass()->GetName() : FString(TEXT("null"));
	}

	UBehaviorTree* GetTree(const UBehaviorTreeGraph& Graph)
	{
		return Cast<UBehaviorTree>(Graph.GetOuter());
	}

	// The tree's editor graph, or null: silently when the tree has none, after a raise for a null tree or a graph of
	// another class.
	UBehaviorTreeGraph* FindGraphOrNull(UBehaviorTree* BehaviorTree)
	{
		if (!BehaviorTree)
		{
			Raise(TEXT("BehaviorTree is null."));
			return nullptr;
		}
		if (UBehaviorTreeGraph* Existing = Cast<UBehaviorTreeGraph>(BehaviorTree->BTGraph))
		{
			return Existing;
		}
		if (BehaviorTree->BTGraph)
		{
			Raise(FString::Printf(TEXT("%s holds a graph of class %s, not a Behavior Tree graph.")
				, *BehaviorTree->GetName(), *BehaviorTree->BTGraph->GetClass()->GetName()));
		}
		return nullptr;
	}

	// The tree's editor graph for a read, or null after a raise. Reads never create one: an asset created by the
	// factory and never opened has none until a write or the editor's RestoreBehaviorTree makes it.
	UBehaviorTreeGraph* FindGraph(UBehaviorTree* BehaviorTree)
	{
		UBehaviorTreeGraph* Graph = FindGraphOrNull(BehaviorTree);
		if (!Graph && BehaviorTree && !BehaviorTree->BTGraph)
		{
			Raise(FString::Printf(TEXT("%s has no editor graph; opening it in the Behavior Tree editor creates one, as does a write ")
				TEXT("such as AddRootComposite on a tree with no compiled root."), *BehaviorTree->GetName()));
		}
		return Graph;
	}

	// For writes only, inside the caller's transaction and after CheckWritable: creates the graph as the editor's
	// RestoreBehaviorTree does on first open, recorded on the tree so undo removes it again.
	UBehaviorTreeGraph* GetOrCreateGraph(UBehaviorTree* BehaviorTree)
	{
		if (UBehaviorTreeGraph* Existing = FindGraphOrNull(BehaviorTree))
		{
			return Existing;
		}
		if (!BehaviorTree || BehaviorTree->BTGraph)
		{
			return nullptr;
		}

		BehaviorTree->Modify();
		const TSubclassOf<UEdGraphSchema> SchemaClass = GetDefault<UBehaviorTreeGraph>()->Schema;
		BehaviorTree->BTGraph = FBlueprintEditorUtils::CreateNewGraph(
			BehaviorTree, TEXT("Behavior Tree"), UBehaviorTreeGraph::StaticClass(), SchemaClass);
		UBehaviorTreeGraph* Graph = CastChecked<UBehaviorTreeGraph>(BehaviorTree->BTGraph);
		Graph->GetSchema()->CreateDefaultNodesForGraph(*Graph);
		Graph->OnCreated();
		Graph->Initialize();
		Graph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags | UBehaviorTreeGraph::KeepRebuildCounter);
		BehaviorTree->MarkPackageDirty();
		return Graph;
	}

	// Script writes never wrap a compiled root in a new editor graph; opening the tree in the editor does that.
	bool CheckNoUnwrappedRoot(const UBehaviorTree& BehaviorTree)
	{
		if (BehaviorTree.BTGraph || !BehaviorTree.RootNode)
		{
			return true;
		}
		Raise(FString::Printf(TEXT("%s has a compiled root but no editor graph; opening it in the Behavior Tree editor creates the graph.")
			, *BehaviorTree.GetName()));
		return false;
	}

	void RaiseNoRootComposite(const UBehaviorTree& BehaviorTree)
	{
		Raise(FString::Printf(TEXT("%s has no root composite to carry root decorators; add one with AddRootComposite first.")
			, *BehaviorTree.GetName()));
	}

	// The node of Graph a subnode hangs from: its ParentNode while that is set and still lists it, else the node whose SubNodes
	// list it; null for a subnode no node of Graph holds. ParentNode is transient, set by the compile and by AddSubNode, so on
	// a loaded tree that has not been compiled this session it is null for every subnode and the scan is what finds the owner.
	UBehaviorTreeGraphNode* FindSubnodeOwner(const UBehaviorTreeGraph& Graph, const UAIGraphNode& SubNode)
	{
		auto Holds = [&SubNode](const UBehaviorTreeGraphNode& Owner)
		{
			return Owner.SubNodes.ContainsByPredicate([&SubNode](const UAIGraphNode* Held)
			{
				return Held == &SubNode;
			});
		};
		UBehaviorTreeGraphNode* Linked = Cast<UBehaviorTreeGraphNode>(SubNode.ParentNode);
		if (Linked && Holds(*Linked) && Graph.Nodes.Contains(Linked))
		{
			return Linked;
		}
		for (UEdGraphNode* Candidate : Graph.Nodes)
		{
			UBehaviorTreeGraphNode* Owner = Cast<UBehaviorTreeGraphNode>(Candidate);
			if (Owner && Holds(*Owner))
			{
				return Owner;
			}
		}
		return nullptr;
	}

	// A removed node keeps its outer; it is live only while the graph lists it or an owner that the graph lists holds it.
	bool IsLiveMainGraphNode(const UBehaviorTreeGraph& Graph, const UEdGraphNode& Node)
	{
		if (Graph.Nodes.Contains(&Node))
		{
			return true;
		}
		const UAIGraphNode* SubNode = Cast<UAIGraphNode>(&Node);
		return SubNode && FindSubnodeOwner(Graph, *SubNode) != nullptr;
	}

	UBehaviorTreeGraph* GetOwningGraph(const UBehaviorTreeGraphNode* Node, const TCHAR* Role)
	{
		if (!Node)
		{
			Raise(FString::Printf(TEXT("%s is null."), Role));
			return nullptr;
		}
		UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(Node->GetOuter());
		if (!Graph)
		{
			Raise(FString::Printf(TEXT("%s (%s) is not part of a Behavior Tree graph."), Role, *NodeLabel(Node)));
			return nullptr;
		}
		if (!IsLiveMainGraphNode(*Graph, *Node))
		{
			Raise(FString::Printf(TEXT("%s (%s) was removed from its graph; the handle is stale."), Role, *NodeLabel(Node)));
			return nullptr;
		}
		return Graph;
	}

	FString GetVirtualPath(const FString& PackageName);

	/** The tree as a script caller knows it: the virtual path of its package, or its name when no content browser answers. */
	FString DisplayPath(const UBehaviorTree& Tree)
	{
		const FString VirtualPath = GetVirtualPath(Tree.GetOutermost()->GetName());
		return VirtualPath.IsEmpty() ? Tree.GetName() : VirtualPath;
	}

	// Whether the user could edit the asset in the content browser; trees in the transient package, such as ones a
	// script builds, have no such policy. Raises on refusal.
	bool CheckWritable(const UBehaviorTree* Tree)
	{
		if (!Tree || Tree->GetOutermost() == GetTransientPackage())
		{
			return true;
		}
		switch (AssetScriptingUtils::GetAssetAccess(*Tree, /*bRequireWritable*/true))
		{
		case AssetScriptingUtils::EAssetAccess::Allowed:
			return true;
		case AssetScriptingUtils::EAssetAccess::ReadOnly:
			Raise(FString::Printf(TEXT("%s is read-only in this editor and cannot be edited."), *DisplayPath(*Tree)));
			return false;
		default:
			Raise(FString::Printf(TEXT("%s is hidden in this editor and cannot be edited."), *DisplayPath(*Tree)));
			return false;
		}
	}

	UBehaviorTreeGraphNode_Root* FindRoot(const UBehaviorTreeGraph& Graph)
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

	int32 CountOutputPins(const UEdGraphNode& Node)
	{
		int32 Count = 0;
		for (const UEdGraphPin* Pin : Node.Pins)
		{
			Count += (Pin && Pin->Direction == EGPD_Output) ? 1 : 0;
		}
		return Count;
	}

	UEdGraphPin* GetOutputPin(UBehaviorTreeGraphNode& Node, int32 OutputPin)
	{
		const int32 Count = CountOutputPins(Node);
		if (OutputPin < 0 || OutputPin >= Count)
		{
			if (Count == 0)
			{
				Raise(FString::Printf(TEXT("%s has no output pins; only the root and composites take children."), *NodeLabel(&Node)));
			}
			else
			{
				Raise(FString::Printf(TEXT("OutputPin %d is out of range: %s has %d output pin(s)."), OutputPin, *NodeLabel(&Node), Count));
			}
			return nullptr;
		}
		return Node.GetOutputPin(OutputPin);
	}

	UEdGraphPin* GetInputPin(UBehaviorTreeGraphNode& Node)
	{
		for (UEdGraphPin* Pin : Node.Pins)
		{
			if (Pin && Pin->Direction == EGPD_Input)
			{
				return Pin;
			}
		}
		return nullptr;
	}

	bool IsSingleLinkPin(const UEdGraphPin& Pin)
	{
		const FName Category = Pin.PinType.PinCategory;
		return Category == UBehaviorTreeEditorTypes::PinCategory_SingleComposite
			|| Category == UBehaviorTreeEditorTypes::PinCategory_SingleTask
			|| Category == UBehaviorTreeEditorTypes::PinCategory_SingleNode;
	}

	// Which output pin of Parent links to Child, or null when Child is not a child of Parent.
	UEdGraphPin* FindLinkingPin(UBehaviorTreeGraphNode& Parent, const UBehaviorTreeGraphNode& Child)
	{
		for (UEdGraphPin* Pin : Parent.Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Output)
			{
				continue;
			}
			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				if (Linked && Linked->GetOwningNode() == &Child)
				{
					return Pin;
				}
			}
		}
		return nullptr;
	}

	TArray<UBehaviorTreeGraphNode*> ToRawArray(const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& Nodes)
	{
		TArray<UBehaviorTreeGraphNode*> Result;
		Result.Reserve(Nodes.Num());
		for (UBehaviorTreeGraphNode* Node : Nodes)
		{
			Result.Add(Node);
		}
		return Result;
	}

	// The nodes linked under OutPin in execution order: X then Y, read from the pin's links.
	// A position set through the generic graph tools leaves those links stale until the next RebuildChildOrder.
	// Stable, so two children at one position keep the order the last compile left; its in-place sort may swap them on the next rebuild.
	TArray<UBehaviorTreeGraphNode*> GetLinkedChildren(const UEdGraphPin& OutPin)
	{
		TArray<UEdGraphPin*> Links = OutPin.LinkedTo;
		Links.RemoveAll([](const UEdGraphPin* Linked) { return Linked == nullptr; });
		Algo::StableSort(Links, [](const UEdGraphPin* A, const UEdGraphPin* B) { return FCompareNodeXLocation()(*A, *B); });
		TArray<UBehaviorTreeGraphNode*> Result;
		Result.Reserve(Links.Num());
		for (const UEdGraphPin* Linked : Links)
		{
			if (UBehaviorTreeGraphNode* Child = Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode()))
			{
				Result.Add(Child);
			}
		}
		return Result;
	}

	// Spreads Siblings evenly from FirstX so RebuildChildOrder sorts them in this order. Callers Modify() them.
	void AssignChildOrder(const TArray<UBehaviorTreeGraphNode*>& Siblings, int32 FirstX)
	{
		for (int32 Index = 0; Index < Siblings.Num(); ++Index)
		{
			Siblings[Index]->NodePosX = FirstX + Index * ChildXSpacing;
		}
	}

	// The X that lands a node at TargetIndex among Siblings, which are in execution order and exclude the node being placed.
	// A closed gap between the two neighbours respaces all Siblings first, in their current order, so the new X differs from both.
	// Siblings must be Modify()'d by the caller.
	int32 ComputeChildXPosition(const UBehaviorTreeGraphNode& Parent, const TArray<UBehaviorTreeGraphNode*>& Siblings, int32 TargetIndex)
	{
		const int32 Count = Siblings.Num();
		if (Count == 0)
		{
			return Parent.NodePosX;
		}
		if (TargetIndex < 0 || TargetIndex >= Count)
		{
			return Siblings[Count - 1]->NodePosX + ChildXSpacing;
		}
		if (TargetIndex == 0)
		{
			return Siblings[0]->NodePosX - ChildXSpacing;
		}
		if (Siblings[TargetIndex]->NodePosX - Siblings[TargetIndex - 1]->NodePosX < MinSiblingXGap)
		{
			AssignChildOrder(Siblings, Siblings[0]->NodePosX);
		}
		return (Siblings[TargetIndex - 1]->NodePosX + Siblings[TargetIndex]->NodePosX) / 2;
	}

	// The graph node class the schema's add menu would give InstanceClass.
	// Null, after a raise, for a graph whose schema is not the Behavior Tree one.
	UClass* GraphNodeClassFor(TNotNull<const UBehaviorTreeGraph*> Graph, TNotNull<UClass*> InstanceClass)
	{
		const UEdGraphSchema_BehaviorTree* Schema = Cast<UEdGraphSchema_BehaviorTree>(Graph->GetSchema());
		if (!Schema)
		{
			Raise(FString::Printf(TEXT("%s uses %s, not a Behavior Tree schema; its nodes cannot be placed from script.")
				, *Graph->GetName(), *GetNameSafe(Graph->GetSchema())));
			return nullptr;
		}
		// the base schema's choice in UEdGraphSchema_BehaviorTree::GetGraphContextActions, by class name;
		// a schema that overrides the protected IsNodeSubtreeTask is not followed
		if (InstanceClass->IsChildOf(UBTCompositeNode::StaticClass()))
		{
			return InstanceClass->GetName() == UBTComposite_SimpleParallel::StaticClass()->GetName()
				? UBehaviorTreeGraphNode_SimpleParallel::StaticClass()
				: UBehaviorTreeGraphNode_Composite::StaticClass();
		}
		return InstanceClass->GetName() == UBTTask_RunBehavior::StaticClass()->GetName()
			? UBehaviorTreeGraphNode_SubtreeTask::StaticClass()
			: *Schema->TaskClass;
	}

	struct FConnectionVerdict
	{
		bool bSchemaAllows = false;
		FString SchemaReason;
		bool bParentSlotOccupied = false;
		bool bChildAlreadyParented = false;
		const UEdGraphNode* Occupant = nullptr;
	};

	// The schema folds "parent pin full" and "child already linked" into one Replace response, so both are read
	// off the pins directly; the schema answers only whether the link is structurally legal.
	FConnectionVerdict EvaluateConnection(const UEdGraphSchema& Schema, const UEdGraphPin& ParentOut, const UEdGraphPin& ChildIn)
	{
		FConnectionVerdict Verdict;
		const FPinConnectionResponse Response = Schema.CanCreateConnection(&ParentOut, &ChildIn);
		Verdict.bSchemaAllows = Response.Response != CONNECT_RESPONSE_DISALLOW;
		Verdict.SchemaReason = Response.Message.ToString();
		Verdict.bChildAlreadyParented = ChildIn.LinkedTo.Num() > 0;
		if (IsSingleLinkPin(ParentOut))
		{
			for (const UEdGraphPin* Linked : ParentOut.LinkedTo)
			{
				if (Linked && Linked->GetOwningNode() != ChildIn.GetOwningNode())
				{
					Verdict.bParentSlotOccupied = true;
					Verdict.Occupant = Linked->GetOwningNode();
					break;
				}
			}
		}
		return Verdict;
	}

	FString OccupiedReason(const UEdGraphNode& Parent, const UEdGraphPin& ParentOut, const UEdGraphNode* Occupant)
	{
		return FString::Printf(
			TEXT("Output pin '%s' of %s takes one link and is already linked to %s; ")
			TEXT("linking here would replace that link. Remove or reparent it first.")
			, *ParentOut.PinName.ToString(), *NodeLabel(&Parent), *NodeLabel(Occupant));
	}

	bool IsSubnode(const UBehaviorTreeGraphNode& Node)
	{
		return Node.IsSubNode() || Node.ParentNode != nullptr;
	}

	void FinishEdit(UBehaviorTreeGraph& Graph, int32 UpdateFlags)
	{
		Graph.NotifyGraphChanged();
		Graph.UpdateAsset(UpdateFlags);
		if (UBehaviorTree* Tree = GetTree(Graph))
		{
			Tree->PostEditChange();
			Tree->MarkPackageDirty();
		}
	}

	// The node linked under the root node's pin, whose decorators compile into UBehaviorTree::RootDecorators.
	UBehaviorTreeGraphNode* FindRootComposite(const UBehaviorTreeGraph& Graph)
	{
		const UBehaviorTreeGraphNode_Root* Root = FindRoot(Graph);
		const UEdGraphPin* RootOut = Root && Root->Pins.Num() > 0 ? Root->Pins[0] : nullptr;
		if (!RootOut || RootOut->LinkedTo.Num() == 0 || !RootOut->LinkedTo[0])
		{
			return nullptr;
		}
		return Cast<UBehaviorTreeGraphNode>(RootOut->LinkedTo[0]->GetOwningNode());
	}

	// The root composite a root decorator hangs on, raising on a null tree, a foreign graph class, an unwrapped compiled root,
	// a tree with no graph (nothing to carry root decorators) and a graph without a root composite.
	UBehaviorTreeGraphNode* FindRootCompositeForWrite(UBehaviorTree* BehaviorTree)
	{
		UBehaviorTreeGraph* Graph = FindGraphOrNull(BehaviorTree);
		if (!Graph)
		{
			if (BehaviorTree && !BehaviorTree->BTGraph && CheckNoUnwrappedRoot(*BehaviorTree))
			{
				RaiseNoRootComposite(*BehaviorTree);
			}
			return nullptr;
		}
		UBehaviorTreeGraphNode* RootComposite = FindRootComposite(*Graph);
		if (!RootComposite)
		{
			RaiseNoRootComposite(*BehaviorTree);
		}
		return RootComposite;
	}

	bool IsRootComposite(const UBehaviorTreeGraphNode& Node, const UBehaviorTreeGraph& Graph)
	{
		return FindRootComposite(Graph) == &Node;
	}

	int32 CountNonInjected(const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& Bucket)
	{
		int32 Count = 0;
		for (const UBehaviorTreeGraphNode* Node : Bucket)
		{
			Count += (Node && !Node->bInjectedNode) ? 1 : 0;
		}
		return Count;
	}

	// The bucket slot a reorder to Index lands in: clamped to the non-injected range, INDEX_NONE when SubNode is not
	// in the bucket.
	int32 ReorderTarget(const UBehaviorTreeGraphNode& SubNode, const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& Bucket, int32 Index)
	{
		const int32 LastIdx = CountNonInjected(Bucket) - 1;
		if (!Bucket.Contains(&SubNode) || LastIdx < 0)
		{
			return INDEX_NONE;
		}
		return (Index < 0 || Index > LastIdx) ? LastIdx : Index;
	}

	// Moves SubNode to Index within its bucket (decorators or services) with the editor's own drag-and-drop
	// reorder, so the typed bucket and the combined SubNodes list stay consistent. Injected decorators sit at
	// the end of their bucket and are never displaced: Index is clamped to the non-injected range. A negative
	// Index, or one past that range, lands last among the non-injected entries.
	void ReorderSubnode(
		UBehaviorTreeGraphNode& Owner, UBehaviorTreeGraphNode& SubNode, const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& Bucket, int32 Index)
	{
		const int32 CurrentIdx = Bucket.IndexOfByKey(&SubNode);
		const int32 Target = ReorderTarget(SubNode, Bucket, Index);
		if (Target == INDEX_NONE || Target == CurrentIdx)
		{
			return;
		}
		// the sibling the node drops in front of: moving earlier targets the node now at Target, moving later
		// the one just past it, or nothing when Target is the last slot
		const int32 AnchorIdx = (Target < CurrentIdx) ? Target : Target + 1;
		UBehaviorTreeGraphNode* Anchor = Bucket.IsValidIndex(AnchorIdx) ? Bucket[AnchorIdx].Get() : nullptr;
		Owner.RemoveSubNode(&SubNode);
		Owner.InsertSubNodeAt(&SubNode, Anchor ? Owner.FindSubNodeDropIndex(Anchor) : 0);
	}

	enum class ESubnodeKind : uint8
	{
		Decorator,
		Service,
	};

	ESubnodeKind KindOf(const UBehaviorTreeGraphNode& Subnode)
	{
		return Subnode.IsA<UBehaviorTreeGraphNode_Service>() ? ESubnodeKind::Service : ESubnodeKind::Decorator;
	}

	const TCHAR* KindName(ESubnodeKind Kind)
	{
		return Kind == ESubnodeKind::Service ? TEXT("service") : TEXT("decorator");
	}

	const TCHAR* const PIERefusal = TEXT("Behavior Tree graphs cannot be edited while a Play In Editor session is running.");

	// The editor's graph is read-only while a PIE or Simulate session runs (FBehaviorTreeEditor::InEditingMode); raises when so.
	bool CheckNotSimulating()
	{
		if (!FBehaviorTreeDebugger::IsPIENotSimulating())
		{
			Raise(PIERefusal);
			return false;
		}
		return true;
	}

	// The target-type and PIE rules of UEdGraphSchema_BehaviorTree::CanMergeNodes, without its drop-only refusal of
	// owners that already carry injected decorators (the editor's add menu allows that and inserts above them).
	// Empty when the attach is allowed.
	FString AttachRefusal(const UBehaviorTreeGraphNode& Owner, ESubnodeKind Kind, const UBehaviorTreeGraph& Graph)
	{
		if (!FBehaviorTreeDebugger::IsPIENotSimulating())
		{
			return PIERefusal;
		}
		if (Owner.IsA<UBehaviorTreeGraphNode_Root>())
		{
			return FString::Printf(TEXT("The root node takes no %ss; attach to the root composite instead."), KindName(Kind));
		}
		if (!Owner.IsA<UBehaviorTreeGraphNode_Composite>() && !Owner.IsA<UBehaviorTreeGraphNode_Task>())
		{
			return FString::Printf(TEXT("%s is not a composite or task and takes no %ss."), *NodeLabel(&Owner), KindName(Kind));
		}
		if (Kind == ESubnodeKind::Service && !Graph.DoesSupportServices())
		{
			return TEXT("This graph does not support services.");
		}
		return FString();
	}

	const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& BucketFor(const UBehaviorTreeGraphNode& Owner, ESubnodeKind Kind)
	{
		return Kind == ESubnodeKind::Service ? Owner.Services : Owner.Decorators;
	}


	// The owner an editable subnode hangs from, raising for a detached or injected one.
	UBehaviorTreeGraphNode* GetEditableSubnodeOwner(UBehaviorTreeGraphNode* Subnode)
	{
		const UBehaviorTreeGraph* Graph = GetOwningGraph(Subnode, TEXT("Subnode"));
		if (!Graph)
		{
			return nullptr;
		}
		UBehaviorTreeGraphNode* Owner = FindSubnodeOwner(*Graph, *Subnode);
		if (!Owner || !BucketFor(*Owner, KindOf(*Subnode)).Contains(Subnode))
		{
			Raise(FString::Printf(TEXT("%s is not a decorator or service attached to a node."), *NodeLabel(Subnode)));
			return nullptr;
		}
		if (Subnode->bInjectedNode)
		{
			Raise(FString::Printf(
				TEXT("%s is injected from the subtree %s runs and cannot be moved or removed; edit the subtree's root decorators instead.")
				, *NodeLabel(Subnode), *NodeLabel(Owner)));
			return nullptr;
		}
		return Owner;
	}

	// Attaches a new subnode graph node of GraphNodeClass to Owner; InstanceClass is null for a composite decorator,
	// whose instances live in its own logic graph.
	UBehaviorTreeGraphNode* AttachNewSubnode(UBehaviorTreeGraphNode* Owner, UClass* GraphNodeClass, UClass* InstanceClass, int32 Index)
	{
		UBehaviorTreeGraph* Graph = GetOwningGraph(Owner, TEXT("Owner"));
		if (!Graph || !CheckWritable(GetTree(*Graph)))
		{
			return nullptr;
		}
		const ESubnodeKind Kind = GraphNodeClass->IsChildOf(UBehaviorTreeGraphNode_Service::StaticClass())
			? ESubnodeKind::Service : ESubnodeKind::Decorator;
		const FString Refusal = AttachRefusal(*Owner, Kind, *Graph);
		if (!Refusal.IsEmpty())
		{
			Raise(Refusal + TEXT(" CanAttachSubnode reports this in advance."));
			return nullptr;
		}

		const FScopedTransaction Transaction(LOCTEXT("AddSubnode", "Add Behavior Tree Subnode"));
		Graph->Modify();
		Owner->Modify();
		if (UBehaviorTree* Tree = GetTree(*Graph))
		{
			Tree->Modify();
		}
		UBehaviorTreeGraphNode* SubNode = NewObject<UBehaviorTreeGraphNode>(Graph, GraphNodeClass, NAME_None, RF_Transactional);
		if (InstanceClass)
		{
			SubNode->ClassData = FGraphNodeClassData(InstanceClass, FString());
		}
		Owner->AddSubNode(SubNode, Graph);
		ReorderSubnode(*Owner, *SubNode, BucketFor(*Owner, Kind), Index);
		FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
		return SubNode;
	}

	bool CheckPlaceable(UClass* InstanceClass, const UClass& RequiredBase)
	{
		if (!InstanceClass || !InstanceClass->IsChildOf(&RequiredBase)
			|| !UBehaviorTreeEditingSubsystem::IsPlaceableNodeClass(InstanceClass))
		{
			Raise(FString::Printf(
				TEXT("%s is not a placeable %s: pass a concrete, non-deprecated subclass the editor's add menu offers (see IsPlaceableNodeClass).")
				, *GetNameSafe(InstanceClass), *RequiredBase.GetName()));
			return false;
		}
		return true;
	}

	// InsertSubNodeAt picks the decorator or service list from the instance (a composite decorator by its class).
	// A plain subnode without an instance would drop out of both lists when re-inserted.
	bool CheckSubnodeHasInstance(TNotNull<const UBehaviorTreeGraphNode*> Subnode, const TCHAR* Verb)
	{
		if (Subnode->NodeInstance || Subnode->IsA<UBehaviorTreeGraphNode_CompositeDecorator>())
		{
			return true;
		}
		Raise(FString::Printf(TEXT("%s has no node instance (its class %s is unknown or not loaded); it cannot be %s, only removed.")
			, *NodeLabel(Subnode), *Subnode->ClassData.GetClassName(), Verb));
		return false;
	}

	UBehaviorTreeGraphNode* AddSubnode(
		UBehaviorTreeGraphNode* Owner, UClass* GraphNodeClass, UClass* InstanceClass, const UClass& RequiredBase, int32 Index)
	{
		if (!GetOwningGraph(Owner, TEXT("Owner")) || !CheckPlaceable(InstanceClass, RequiredBase))
		{
			return nullptr;
		}
		return AttachNewSubnode(Owner, GraphNodeClass, InstanceClass, Index);
	}

	// The composite decorator and its logic graph behind a graph node, raising when it is something else.
	UBehaviorTreeGraphNode_CompositeDecorator* GetCompositeDecorator(UBehaviorTreeGraphNode* Node, UBehaviorTreeDecoratorGraph*& OutLogicGraph)
	{
		OutLogicGraph = nullptr;
		if (!GetOwningGraph(Node, TEXT("CompositeDecorator")))
		{
			return nullptr;
		}
		UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(Node);
		OutLogicGraph = Composite ? Cast<UBehaviorTreeDecoratorGraph>(Composite->GetBoundGraph()) : nullptr;
		if (!OutLogicGraph)
		{
			Raise(FString::Printf(TEXT("%s is not a composite decorator with a logic graph."), *NodeLabel(Node)));
			return nullptr;
		}
		return Composite;
	}

	// The composite decorator whose logic graph holds an inner node, raising for anything else.
	UBehaviorTreeGraphNode_CompositeDecorator* GetLogicGraphOwner(
		UBehaviorTreeDecoratorGraphNode* Node, UBehaviorTreeDecoratorGraph*& OutLogicGraph, const TCHAR* Role)
	{
		OutLogicGraph = nullptr;
		if (!Node)
		{
			Raise(FString::Printf(TEXT("%s is null."), Role));
			return nullptr;
		}
		OutLogicGraph = Cast<UBehaviorTreeDecoratorGraph>(Node->GetOuter());
		UBehaviorTreeGraphNode_CompositeDecorator* Composite = OutLogicGraph
			? Cast<UBehaviorTreeGraphNode_CompositeDecorator>(OutLogicGraph->GetOuter()) : nullptr;
		if (!Composite || !Cast<UBehaviorTreeGraph>(Composite->GetOuter()))
		{
			Raise(FString::Printf(TEXT("%s (%s) is not inside a composite decorator's logic graph."), Role, *Node->GetName()));
			OutLogicGraph = nullptr;
			return nullptr;
		}
		// a removed node keeps its outer; the composite itself may have been removed from the tree
		if (!OutLogicGraph->Nodes.Contains(Node) || !GetOwningGraph(Composite, Role))
		{
			if (!OutLogicGraph->Nodes.Contains(Node))
			{
				Raise(FString::Printf(TEXT("%s (%s) was removed from its logic graph; the handle is stale."), Role, *Node->GetName()));
			}
			OutLogicGraph = nullptr;
			return nullptr;
		}
		return Composite;
	}

	// Injected copies are refreshed from the subtree, so an edit to one is lost; the subtree is where it is edited.
	bool CheckEditableComposite(const UBehaviorTreeGraphNode_CompositeDecorator& Composite)
	{
		if (Composite.bInjectedNode)
		{
			Raise(FString::Printf(TEXT("%s is injected from a subtree; edit it in that subtree."), *Composite.GetDescription().ToString()));
			return false;
		}
		return true;
	}

	UBehaviorTreeDecoratorGraphNode_Logic* FindOutputNode(const UBehaviorTreeDecoratorGraph& LogicGraph)
	{
		for (UEdGraphNode* Node : LogicGraph.Nodes)
		{
			UBehaviorTreeDecoratorGraphNode_Logic* Logic = Cast<UBehaviorTreeDecoratorGraphNode_Logic>(Node);
			if (Logic && Logic->LogicMode == EDecoratorLogicMode::Sink)
			{
				return Logic;
			}
		}
		return nullptr;
	}

	// Runs the mutation on a composite decorator's logic graph inside one transaction and recompiles the tree.
	template <typename FuncType>
	void EditLogicGraph(
		UBehaviorTreeGraphNode_CompositeDecorator& Composite, UBehaviorTreeDecoratorGraph& LogicGraph, const FText& Description, FuncType&& Edit)
	{
		UBehaviorTreeGraph& Graph = *CastChecked<UBehaviorTreeGraph>(Composite.GetOuter());

		const FScopedTransaction Transaction(Description);
		Graph.Modify();
		Composite.Modify();
		LogicGraph.Modify();
		if (UBehaviorTree* Tree = GetTree(Graph))
		{
			Tree->Modify();
		}
		Edit();
		Composite.OnInnerGraphChanged();
		LogicGraph.NotifyGraphChanged();
		FinishEdit(Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
	}

	UBehaviorTreeDecoratorGraphNode* SpawnLogicGraphNode(UBehaviorTreeDecoratorGraph& LogicGraph, UBehaviorTreeDecoratorGraphNode* Node)
	{
		Node->CreateNewGuid();
		// to the left of the output node, stacked below the nodes already there
		const UBehaviorTreeDecoratorGraphNode_Logic* Output = FindOutputNode(LogicGraph);
		Node->NodePosX = (Output ? Output->NodePosX : 0) - ChildXSpacing;
		Node->NodePosY = (Output ? Output->NodePosY : 0) + (LogicGraph.Nodes.Num() - 1) * (ChildYSpacing / 2);
		LogicGraph.AddNode(Node, /*bFromUI*/false, /*bSelectNewNode*/false);
		Node->PostPlacedNewNode();
		Node->AllocateDefaultPins();
		return Node;
	}

	UBehaviorTreeGraphNode* AddChild(
		UBehaviorTreeGraphNode* Parent, UClass* InstanceClass, const UClass& RequiredBase, int32 Index, int32 OutputPin)
	{
		UBehaviorTreeGraph* Graph = GetOwningGraph(Parent, TEXT("Parent"));
		if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
		{
			return nullptr;
		}
		if (!CheckPlaceable(InstanceClass, RequiredBase))
		{
			return nullptr;
		}
		UEdGraphPin* ParentOut = GetOutputPin(*Parent, OutputPin);
		if (!ParentOut)
		{
			return nullptr;
		}

		// the candidate gets pins but no instance until the schema has accepted it, so a refusal leaves nothing behind
		UClass* GraphNodeClass = GraphNodeClassFor(Graph, InstanceClass);
		if (!GraphNodeClass)
		{
			return nullptr;
		}
		UBehaviorTreeGraphNode* Child = NewObject<UBehaviorTreeGraphNode>(Graph, GraphNodeClass, NAME_None, RF_Transactional);
		Child->ClassData = FGraphNodeClassData(InstanceClass, FString());
		Child->AllocateDefaultPins();
		UEdGraphPin* ChildIn = GetInputPin(*Child);
		if (!ChildIn)
		{
			Child->MarkAsGarbage();
			Raise(FString::Printf(TEXT("%s creates a graph node without an input pin and cannot hang under a parent."), *InstanceClass->GetName()));
			return nullptr;
		}

		const FConnectionVerdict Verdict = EvaluateConnection(*Graph->GetSchema(), *ParentOut, *ChildIn);
		if (!Verdict.bSchemaAllows || Verdict.bParentSlotOccupied)
		{
			Child->MarkAsGarbage();
			Raise(Verdict.bSchemaAllows
				? OccupiedReason(*Parent, *ParentOut, Verdict.Occupant)
				: FString::Printf(TEXT("Cannot link %s under %s: %s. CanConnectNodes reports this in advance.")
					, *InstanceClass->GetName(), *NodeLabel(Parent), *Verdict.SchemaReason));
			return nullptr;
		}

		const FScopedTransaction Transaction(LOCTEXT("AddNode", "Add Behavior Tree Node"));
		Graph->Modify();
		Parent->Modify();
		if (UBehaviorTree* Tree = GetTree(*Graph))
		{
			Tree->Modify();
		}

		const TArray<UBehaviorTreeGraphNode*> Siblings = GetLinkedChildren(*ParentOut);
		for (UBehaviorTreeGraphNode* Sibling : Siblings)
		{
			Sibling->Modify();
		}
		Child->NodePosX = ComputeChildXPosition(*Parent, Siblings, Index);
		Child->NodePosY = Parent->NodePosY + ChildYSpacing;
		Child->CreateNewGuid();
		Graph->AddNode(Child, /*bFromUI*/false, /*bSelectNewNode*/false);
		Child->PostPlacedNewNode();
		const bool bLinked = Graph->GetSchema()->TryCreateConnection(ParentOut, ChildIn);
		ensureMsgf(bLinked, TEXT("The schema refused to link %s under %s after accepting the same pins."), *NodeLabel(Child), *NodeLabel(Parent));
		Graph->RebuildChildOrder(Parent);
		FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
		return Child;
	}

	// The parent and pin a node hangs from, or null for the root and detached nodes.
	UEdGraphPin* FindParentPin(UBehaviorTreeGraphNode& Node, UBehaviorTreeGraphNode*& OutParent)
	{
		OutParent = nullptr;
		UEdGraphPin* NodeIn = GetInputPin(Node);
		if (!NodeIn || NodeIn->LinkedTo.Num() == 0 || !NodeIn->LinkedTo[0])
		{
			return nullptr;
		}
		OutParent = Cast<UBehaviorTreeGraphNode>(NodeIn->LinkedTo[0]->GetOwningNode());
		return OutParent ? NodeIn->LinkedTo[0] : nullptr;
	}

	// Children of every output pin, pins in order, children in execution order.
	TArray<UBehaviorTreeGraphNode*> GetAllChildren(UBehaviorTreeGraphNode& Node)
	{
		TArray<UBehaviorTreeGraphNode*> Result;
		for (UEdGraphPin* Pin : Node.Pins)
		{
			if (Pin && Pin->Direction == EGPD_Output)
			{
				Result.Append(GetLinkedChildren(*Pin));
			}
		}
		return Result;
	}

	// Whether Node is a composite or task (not the root node, not a subnode), raising otherwise; also refuses the
	// root composite while it carries root decorators, which the compiled tree would drop.
	bool CheckStructuralNode(UBehaviorTreeGraphNode& Node, UBehaviorTreeGraph& Graph, const TCHAR* Verb)
	{
		if (Node.IsA<UBehaviorTreeGraphNode_Root>())
		{
			Raise(FString::Printf(TEXT("The root node cannot be %s."), Verb));
			return false;
		}
		if (IsSubnode(Node))
		{
			Raise(FString::Printf(TEXT("%s is a decorator or service, not a composite or task."), *NodeLabel(&Node)));
			return false;
		}
		if (IsRootComposite(Node, Graph) && CountNonInjected(Node.Decorators) > 0)
		{
			Raise(FString::Printf(
				TEXT("%s is the root composite and carries %d root decorator(s), which the compiled tree would drop; remove them first.")
				, *NodeLabel(&Node), CountNonInjected(Node.Decorators)));
			return false;
		}
		return true;
	}

	void CollectBranch(UBehaviorTreeGraphNode& Node, TArray<UBehaviorTreeGraphNode*>& OutBranch)
	{
		OutBranch.Add(&Node);
		for (UEdGraphPin* Pin : Node.Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Output)
			{
				continue;
			}
			for (UBehaviorTreeGraphNode* Child : GetLinkedChildren(*Pin))
			{
				if (!OutBranch.Contains(Child))
				{
					CollectBranch(*Child, OutBranch);
				}
			}
		}
	}

	bool HoldsInstance(const UBehaviorTreeGraphNode& GraphNode, const UBTNode& Instance)
	{
		if (GraphNode.NodeInstance == &Instance)
		{
			return true;
		}
		if (const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(&GraphNode))
		{
			// the logic graph's nodes rather than CollectDecoratorData, which walks from the root and skips unwired conditions
			const UEdGraph* Logic = Composite->GetBoundGraph();
			if (!Logic)
			{
				return false;
			}
			for (const UEdGraphNode* LogicNode : Logic->Nodes)
			{
				const UBehaviorTreeDecoratorGraphNode_Decorator* Condition = Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(LogicNode);
				if (Condition && Condition->NodeInstance == &Instance)
				{
					return true;
				}
			}
		}
		return false;
	}
} // namespace UE::BehaviorTreeEditing::Private

// ------------------------------------------------------------------ //
// Read and traverse
// ------------------------------------------------------------------ //

UBehaviorTreeGraph* UBehaviorTreeEditingSubsystem::GetGraph(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return FindGraph(BehaviorTree);
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::GetRootGraphNode(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = FindGraph(BehaviorTree);
	if (!Graph)
	{
		return nullptr;
	}
	UBehaviorTreeGraphNode_Root* Root = FindRoot(*Graph);
	if (!Root)
	{
		Raise(FString::Printf(TEXT("The graph of %s has no root node."), *BehaviorTree->GetName()));
		return nullptr;
	}
	return Root;
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeEditingSubsystem::GetChildGraphNodes(UBehaviorTreeGraphNode* Parent, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetOwningGraph(Parent, TEXT("Parent")))
	{
		return {};
	}
	UEdGraphPin* ParentOut = GetOutputPin(*Parent, OutputPin);
	return ParentOut ? GetLinkedChildren(*ParentOut) : TArray<UBehaviorTreeGraphNode*>();
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeEditingSubsystem::GetDecoratorGraphNodes(UBehaviorTreeGraphNode* Owner)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetOwningGraph(Owner, TEXT("Owner")))
	{
		return {};
	}
	return ToRawArray(Owner->Decorators);
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeEditingSubsystem::GetServiceGraphNodes(UBehaviorTreeGraphNode* Owner)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetOwningGraph(Owner, TEXT("Owner")))
	{
		return {};
	}
	return ToRawArray(Owner->Services);
}

UBTNode* UBehaviorTreeEditingSubsystem::GetNodeInstance(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetOwningGraph(GraphNode, TEXT("GraphNode")))
	{
		return nullptr;
	}
	if (GraphNode->IsA<UBehaviorTreeGraphNode_Root>())
	{
		Raise(TEXT("The root graph node has no node instance; the tree's root composite is its child."));
		return nullptr;
	}
	if (GraphNode->IsA<UBehaviorTreeGraphNode_CompositeDecorator>())
	{
		Raise(FString::Printf(TEXT("%s is a composite decorator and has no node instance of its own; its conditions are the instances ")
			TEXT("of its logic graph, see GetCompositeDecoratorGraphNodes and GetCompositeDecoratorLogic."), *NodeLabel(GraphNode)));
		return nullptr;
	}
	UBTNode* Instance = Cast<UBTNode>(GraphNode->NodeInstance);
	if (!Instance)
	{
		Raise(FString::Printf(TEXT("%s has no node instance: its class (%s) is unknown or not loaded.")
			, *GraphNode->GetName(), *GraphNode->ClassData.GetClassName()));
		return nullptr;
	}
	return Instance;
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::GetGraphNode(UBTNode* NodeInstance)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!NodeInstance)
	{
		Raise(TEXT("NodeInstance is null."));
		return nullptr;
	}
	UBehaviorTree* Tree = NodeInstance->GetTypedOuter<UBehaviorTree>();
	UBehaviorTreeGraph* Graph = Tree ? Cast<UBehaviorTreeGraph>(Tree->BTGraph) : nullptr;
	if (!Graph)
	{
		Raise(FString::Printf(TEXT("%s is not owned by a Behavior Tree with a graph."), *NodeInstance->GetName()));
		return nullptr;
	}
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		UBehaviorTreeGraphNode* GraphNode = Cast<UBehaviorTreeGraphNode>(Node);
		if (!GraphNode)
		{
			continue;
		}
		if (HoldsInstance(*GraphNode, *NodeInstance))
		{
			return GraphNode;
		}
		for (const TArray<TObjectPtr<UBehaviorTreeGraphNode>>* Bucket : { &GraphNode->Decorators, &GraphNode->Services })
		{
			for (UBehaviorTreeGraphNode* Subnode : *Bucket)
			{
				if (Subnode && HoldsInstance(*Subnode, *NodeInstance))
				{
					return Subnode;
				}
			}
		}
	}
	Raise(FString::Printf(TEXT("%s is not wrapped by any graph node of %s; it is stale or was compiled from a removed node.")
		, *NodeInstance->GetName(), *Tree->GetName()));
	return nullptr;
}

UBehaviorTree* UBehaviorTreeEditingSubsystem::GetSubtree(UBTNode* RunBehaviorNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!RunBehaviorNode)
	{
		Raise(TEXT("RunBehaviorNode is null."));
		return nullptr;
	}
	UBTTask_RunBehavior* RunBehavior = Cast<UBTTask_RunBehavior>(RunBehaviorNode);
	if (!RunBehavior)
	{
		Raise(FString::Printf(TEXT("%s is a %s, not a Run Behavior task."), *RunBehaviorNode->GetName(), *RunBehaviorNode->GetClass()->GetName()));
		return nullptr;
	}
	return RunBehavior->GetSubtreeAsset();
}

FString UBehaviorTreeEditingSubsystem::GetNodeErrorMessage(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return GetOwningGraph(GraphNode, TEXT("GraphNode")) ? GraphNode->ErrorMessage : FString();
}

bool UBehaviorTreeEditingSubsystem::IsInjectedNode(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return GetOwningGraph(GraphNode, TEXT("GraphNode")) && GraphNode->bInjectedNode;
}

bool UBehaviorTreeEditingSubsystem::IsRootLevelNode(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	const UBehaviorTreeGraph* Graph = GetOwningGraph(GraphNode, TEXT("GraphNode"));
	if (!Graph)
	{
		return false;
	}
	// from the graph, not bRootLevel: the flag is written by the compile only, so it is unset on a loaded tree
	// that was never compiled and stays set on a root composite after it is unlinked
	const UBehaviorTreeGraphNode* RootComposite = FindRootComposite(*Graph);
	return RootComposite && (RootComposite == GraphNode || RootComposite->Decorators.Contains(GraphNode));
}

namespace UE::BehaviorTreeEditing::Private
{
	const TCHAR* const GeneratedClassSuffix = TEXT("_C");

	// The asset a Blueprint node class comes from: its generated class name minus the suffix, in its package.
	FSoftObjectPath MakeBlueprintAssetPath(const FString& PackageName, const FString& ClassName)
	{
		const FString AssetName = ClassName.EndsWith(GeneratedClassSuffix) ? ClassName.LeftChop(FCString::Strlen(GeneratedClassSuffix)) : ClassName;
		return FSoftObjectPath(PackageName + TEXT(".") + AssetName);
	}

	bool IsVisibleBlueprint(const FString& PackageName, const FString& ClassName)
	{
		return AssetScriptingUtils::GetAssetAccess(MakeBlueprintAssetPath(PackageName, ClassName), /*bRequireWritable*/false)
			== AssetScriptingUtils::EAssetAccess::Allowed;
	}

	// Empty without a content browser subsystem; a package is never reported by its internal path.
	FString GetVirtualPath(const FString& PackageName)
	{
		UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
		FName VirtualPath;
		if (ContentBrowserData)
		{
			ContentBrowserData->ConvertInternalPathToVirtual(FStringView(PackageName), VirtualPath);
		}
		return VirtualPath.IsNone() ? FString() : VirtualPath.ToString();
	}

	bool TryGetInternalPath(const FString& VirtualPath, FString& OutPackageName)
	{
		UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
		return ContentBrowserData
			&& ContentBrowserData->TryConvertVirtualPath(FStringView(VirtualPath), OutPackageName) == EContentBrowserPathType::Internal;
	}
} // namespace UE::BehaviorTreeEditing::Private

TArray<FBehaviorTreeNodeClassInfo> UBehaviorTreeEditingSubsystem::GetPlaceableNodeClasses(TSubclassOf<UBTNode> BaseClass)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!*BaseClass)
	{
		Raise(TEXT("BaseClass is null; pass BTNode or one of its subclasses."));
		return {};
	}
	FBehaviorTreeEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FBehaviorTreeEditorModule>(TEXT("BehaviorTreeEditor"));
	TArray<FGraphNodeClassData> Placeable;
	EditorModule.GetOrCreateClassCache()->GatherClasses(*BaseClass, Placeable);

	TArray<FBehaviorTreeNodeClassInfo> Result;
	Result.Reserve(Placeable.Num());
	for (FGraphNodeClassData& Data : Placeable)
	{
		FBehaviorTreeNodeClassInfo Info;
		Info.ClassName = Data.GetClassName();
		Info.DisplayName = Data.ToString();
		Info.Category = Data.GetCategory();
		Info.Tooltip = Data.GetTooltip();
		Info.bIsBlueprint = Data.IsBlueprint();
		if (Info.bIsBlueprint)
		{
			const FString PackageName = Data.GetPackageName();
			Info.GeneratedClassPackage = GetVirtualPath(PackageName);
			if (Info.GeneratedClassPackage.IsEmpty() || !IsVisibleBlueprint(PackageName, Info.ClassName))
			{
				continue;
			}
			// a loaded generated class is found by path; an unloaded one stays null rather than loading the package here
			Info.LoadedClass = FindObject<UClass>(nullptr, *(PackageName + TEXT(".") + Info.ClassName));
		}
		else
		{
			Info.LoadedClass = Data.GetClass();
		}
		Result.Add(MoveTemp(Info));
	}
	return Result;
}

UClass* UBehaviorTreeEditingSubsystem::LoadNodeClass(const FBehaviorTreeNodeClassInfo& Info)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UClass* LoadedClass = Info.LoadedClass;
	if (!Info.bIsBlueprint)
	{
		if (!LoadedClass)
		{
			LoadedClass = FindFirstObject<UClass>(*Info.ClassName, EFindFirstObjectOptions::NativeFirst);
		}
		if (!LoadedClass || !LoadedClass->HasAnyClassFlags(CLASS_Native))
		{
			Raise(FString::Printf(TEXT("No native class named %s is loaded."), *Info.ClassName));
			return nullptr;
		}
	}
	else
	{
		FString PackageName;
		if (!TryGetInternalPath(Info.GeneratedClassPackage, PackageName))
		{
			Raise(FString::Printf(TEXT("%s is not a content path the content browser knows."), *Info.GeneratedClassPackage));
			return nullptr;
		}
		// checked again for a class already loaded, since the folder may have been hidden after the listing
		if (!IsVisibleBlueprint(PackageName, Info.ClassName))
		{
			Raise(FString::Printf(TEXT("%s is hidden from the user or not allowed; it cannot be loaded from script."), *Info.GeneratedClassPackage));
			return nullptr;
		}
		// a Blueprint recompiled since the listing leaves the listed class behind as REINST_; the package holds the current one
		if (LoadedClass && (LoadedClass->HasAnyClassFlags(CLASS_NewerVersionExists) || LoadedClass->GetOutermost()->GetName() != PackageName))
		{
			LoadedClass = nullptr;
		}
		if (!LoadedClass)
		{
			UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_NoRedirects);
			if (!Package)
			{
				Raise(FString::Printf(TEXT("%s failed to load."), *Info.GeneratedClassPackage));
				return nullptr;
			}
			Package->FullyLoad();
			LoadedClass = FindObject<UClass>(Package, *Info.ClassName);
			if (!LoadedClass)
			{
				Raise(FString::Printf(TEXT("%s holds no class named %s."), *Info.GeneratedClassPackage, *Info.ClassName));
				return nullptr;
			}
		}
	}
	if (!LoadedClass->IsChildOf(UBTNode::StaticClass()))
	{
		Raise(FString::Printf(TEXT("%s is not a Behavior Tree node class."), *Info.ClassName));
		return nullptr;
	}
	return LoadedClass;
}

bool UBehaviorTreeEditingSubsystem::IsPlaceableNodeClass(TSubclassOf<UBTNode> NodeClass)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!*NodeClass)
	{
		return false;
	}
	FBehaviorTreeEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FBehaviorTreeEditorModule>(TEXT("BehaviorTreeEditor"));
	// what the add menu lists, matched as the class cache identifies classes: by name, and by package for a Blueprint
	TArray<FGraphNodeClassData> Available;
	EditorModule.GetOrCreateClassCache()->GatherClasses(UBTNode::StaticClass(), Available);
	const FString ClassName = NodeClass->GetName();
	const FString PackageName = NodeClass->GetPackage()->GetName();
	return Available.ContainsByPredicate([&ClassName, &PackageName](const FGraphNodeClassData& Data)
	{
		return Data.GetClassName() == ClassName && (!Data.IsBlueprint() || Data.GetPackageName() == PackageName);
	});
}

// ------------------------------------------------------------------ //
// Editor selection
// ------------------------------------------------------------------ //

namespace UE::BehaviorTreeEditing::Private
{
	// Whether Node is a live node of one of Tree's graphs: listed by the main graph or held by a listed owner, or listed by the
	// logic graph of a composite decorator that is itself held. Removed nodes keep their outer chain, so the outer is not enough.
	bool IsLiveNodeOf(const UEdGraphNode& Node, const UBehaviorTree& Tree, UEdGraph*& OutGraph)
	{
		OutGraph = Node.GetGraph();
		if (!OutGraph || OutGraph->GetTypedOuter<UBehaviorTree>() != &Tree)
		{
			return false;
		}
		if (const UBehaviorTreeGraph* MainGraph = Cast<UBehaviorTreeGraph>(OutGraph))
		{
			return IsLiveMainGraphNode(*MainGraph, Node);
		}
		if (const UBehaviorTreeDecoratorGraph* LogicGraph = Cast<UBehaviorTreeDecoratorGraph>(OutGraph))
		{
			const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(LogicGraph->GetOuter());
			const UBehaviorTreeGraph* MainGraph = Composite ? Cast<UBehaviorTreeGraph>(Composite->GetOuter()) : nullptr;
			return LogicGraph->Nodes.Contains(&Node) && MainGraph && IsLiveMainGraphNode(*MainGraph, *Composite);
		}
		return false;
	}

	// The open Behavior Tree editor of a tree (non-null), raising when there is none.
	FBehaviorTreeEditor* GetOpenEditor(UBehaviorTree* Tree)
	{
		UAssetEditorSubsystem* AssetEditors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		IAssetEditorInstance* Instance = AssetEditors ? AssetEditors->FindEditorForAsset(Tree, /*bFocusIfOpen*/false) : nullptr;
		if (!Instance || Instance->GetEditorName() != TEXT("Behavior Tree"))
		{
			Raise(FString::Printf(TEXT("%s has no open Behavior Tree editor; open it with AssetEditorSubsystem.open_editor_for_assets.")
				, *Tree->GetName()));
			return nullptr;
		}
		return static_cast<FBehaviorTreeEditor*>(static_cast<IBehaviorTreeEditor*>(Instance));
	}
} // namespace UE::BehaviorTreeEditing::Private

TArray<UEdGraphNode*> UBehaviorTreeEditingSubsystem::GetSelectedGraphNodes(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetGraph(BehaviorTree))
	{
		return {};
	}
	TArray<UEdGraphNode*> Result;
	if (const FBehaviorTreeEditor* Editor = GetOpenEditor(BehaviorTree))
	{
		for (UObject* Selected : Editor->GetSelectedNodes())
		{
			if (UEdGraphNode* Node = Cast<UEdGraphNode>(Selected))
			{
				Result.Add(Node);
			}
		}
	}
	return Result;
}

void UBehaviorTreeEditingSubsystem::SelectGraphNodes(UBehaviorTree* BehaviorTree, const TArray<UEdGraphNode*>& Nodes)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!GetGraph(BehaviorTree))
	{
		return;
	}
	if (Nodes.Num() == 0)
	{
		Raise(TEXT("Nodes is empty."));
		return;
	}
	UEdGraph* SharedGraph = nullptr;
	for (UEdGraphNode* Node : Nodes)
	{
		if (!Node)
		{
			Raise(TEXT("Nodes holds a null."));
			return;
		}
		UEdGraph* Graph = nullptr;
		if (!IsLiveNodeOf(*Node, *BehaviorTree, Graph))
		{
			Raise(FString::Printf(TEXT("%s is not a node of a graph of %s."), *Node->GetName(), *BehaviorTree->GetName()));
			return;
		}
		if (SharedGraph && Graph != SharedGraph)
		{
			Raise(TEXT("Nodes belong to different graphs; select within one graph at a time."));
			return;
		}
		SharedGraph = Graph;
	}
	if (FBehaviorTreeEditor* Editor = GetOpenEditor(BehaviorTree))
	{
		Editor->SelectNodes(Nodes);
	}
}

// ------------------------------------------------------------------ //
// Node implementation
// ------------------------------------------------------------------ //

namespace UE::BehaviorTreeEditing::Private
{
	// the class UBehaviorTreeGraphNode::GetNodeContextMenuActions offers to open; null after a raise
	const UClass* GetImplementedNodeClass(UBehaviorTreeGraphNode* GraphNode)
	{
		const UBTNode* Instance = UBehaviorTreeEditingSubsystem::GetNodeInstance(GraphNode);
		return Instance ? Instance->GetClass() : nullptr;
	}

	bool CheckBlueprintVisible(const UObject& Blueprint, const UClass& NodeClass)
	{
		if (AssetScriptingUtils::GetAssetAccess(Blueprint, /*bRequireWritable*/false) != AssetScriptingUtils::EAssetAccess::Allowed)
		{
			Raise(FString::Printf(TEXT("The Blueprint implementing %s is not visible to the user."), *NodeClass.GetAuthoredName()));
			return false;
		}
		return true;
	}

	// the C++ policy is bound on GUnrealEd's options, so without GUnrealEd (a commandlet) it cannot be read
	bool CheckCPPAllowed(const UClass& NodeClass)
	{
		if (!GUnrealEd)
		{
			Raise(FString::Printf(TEXT("%s has no Blueprint, and without the full editor (as in a commandlet) the C++ policy cannot be read.")
				, *NodeClass.GetAuthoredName()));
			return false;
		}
		if (!GUnrealEd->GetUnrealEdOptions()->IsCPPAllowed())
		{
			Raise(FString::Printf(TEXT("%s has no Blueprint and this editor does not allow C++."), *NodeClass.GetAuthoredName()));
			return false;
		}
		return true;
	}

	// GUnrealEd is required as well, ahead of FSourceCodeNavigation::CanNavigateToClass, which ensures on it
	bool CheckEditorUI(const UClass& NodeClass)
	{
		if (!GUnrealEd || !FSlateApplication::IsInitialized())
		{
			Raise(FString::Printf(TEXT("There is no editor user interface to open the implementation of %s in."), *NodeClass.GetAuthoredName()));
			return false;
		}
		return true;
	}

	bool CheckNative(const UClass& NodeClass)
	{
		if (!NodeClass.HasAnyClassFlags(CLASS_Native))
		{
			Raise(FString::Printf(TEXT("%s has neither a Blueprint nor source code in this editor (a cooked class)."), *NodeClass.GetAuthoredName()));
			return false;
		}
		return true;
	}

	void RaiseHeaderNotFound(const UClass& NodeClass)
	{
		Raise(FString::Printf(TEXT("The header of %s (module %s) is not found; this editor has no source for it.")
			, *NodeClass.GetAuthoredName(), *FPackageName::GetShortName(NodeClass.GetOutermost()->GetName())));
	}
}

FBehaviorTreeNodeImplementation UBehaviorTreeEditingSubsystem::GetNodeImplementation(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	FBehaviorTreeNodeImplementation Result;
	const UClass* NodeClass = GetImplementedNodeClass(GraphNode);
	if (!NodeClass)
	{
		return Result;
	}

	if (const UObject* Blueprint = NodeClass->ClassGeneratedBy)
	{
		if (CheckBlueprintVisible(*Blueprint, *NodeClass))
		{
			Result.BlueprintPath = AssetScriptingUtils::ConvertToVirtualPath(Blueprint->GetPathName());
		}
		return Result;
	}

	if (!CheckCPPAllowed(*NodeClass) || !CheckNative(*NodeClass))
	{
		return Result;
	}
	// the existence check FSourceCodeNavigation::NavigateToClass makes before opening the header
	FString HeaderPath;
	if (!FSourceCodeNavigation::FindClassHeaderPath(NodeClass, HeaderPath) || IFileManager::Get().FileSize(*HeaderPath) == INDEX_NONE)
	{
		RaiseHeaderNotFound(*NodeClass);
		return Result;
	}
	Result.HeaderPath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*HeaderPath);
	FString SourcePath;
	if (FSourceCodeNavigation::FindClassSourcePath(NodeClass, SourcePath))
	{
		Result.SourcePath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*SourcePath);
	}
	return Result;
}

void UBehaviorTreeEditingSubsystem::OpenNodeImplementation(UBehaviorTreeGraphNode* GraphNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	const UClass* NodeClass = GetImplementedNodeClass(GraphNode);
	if (!NodeClass || !CheckEditorUI(*NodeClass))
	{
		return;
	}

	if (UObject* Blueprint = NodeClass->ClassGeneratedBy)
	{
		if (!CheckBlueprintVisible(*Blueprint, *NodeClass))
		{
			return;
		}
		// taken up front: OpenEditorForAsset can fail after a listener of its open request destroyed the Blueprint
		const FString BlueprintPath = AssetScriptingUtils::ConvertToVirtualPath(Blueprint->GetPathName());
		UAssetEditorSubsystem* AssetEditors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!AssetEditors || !AssetEditors->OpenEditorForAsset(Blueprint))
		{
			Raise(FString::Printf(TEXT("The Blueprint editor did not open for %s."), *BlueprintPath));
		}
		return;
	}

	if (!CheckCPPAllowed(*NodeClass))
	{
		return;
	}
	// a registered ISourceCodeNavigationHandler can accept a non-native class, as it does for the context menu
	if (!FSourceCodeNavigation::CanNavigateToClass(NodeClass))
	{
		if (!CheckNative(*NodeClass))
		{
			return;
		}
		Raise(FString::Printf(TEXT("This editor cannot open source code for %s: no IDE is available. GetNodeImplementation returns the file paths.")
			, *NodeClass->GetAuthoredName()));
		return;
	}
	if (!FSourceCodeNavigation::NavigateToClass(NodeClass))
	{
		RaiseHeaderNotFound(*NodeClass);
	}
}

// ------------------------------------------------------------------ //
// Search
// ------------------------------------------------------------------ //

namespace UE::BehaviorTreeEditing::Private
{
	bool SubnodeMatches(const TArray<FString>& Tokens, EBehaviorTreeSearchType SearchType, const UEdGraphNode& Node, const UObject* Instance)
	{
		using namespace UE::BehaviorTreeScripting::Private;
		return StringMatchesSearchTokens(Tokens, GetSubnodeSearchString(Node, Node.GetNodeTitle(ENodeTitleType::ListView).ToString(), Instance))
			|| InstancePropertyMatchesSearchTokens(Tokens, SearchType, Instance);
	}

	// a decorator or service as the panel matches it; a composite decorator also through the conditions of its logic graph
	bool BehaviorTreeSubnodeMatches(const TArray<FString>& Tokens, EBehaviorTreeSearchType SearchType, const UBehaviorTreeGraphNode& Subnode)
	{
		if (SubnodeMatches(Tokens, SearchType, Subnode, Subnode.NodeInstance))
		{
			return true;
		}
		const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(&Subnode);
		const UEdGraph* LogicGraph = Composite ? Composite->GetBoundGraph() : nullptr;
		if (!LogicGraph)
		{
			return false;
		}
		for (const UEdGraphNode* Inner : LogicGraph->Nodes)
		{
			const UBehaviorTreeDecoratorGraphNode_Decorator* Condition = Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(Inner);
			if (Condition && SubnodeMatches(Tokens, SearchType, *Condition, Condition->NodeInstance))
			{
				return true;
			}
		}
		return false;
	}
} // namespace UE::BehaviorTreeEditing::Private

TArray<UEdGraphNode*> UBehaviorTreeEditingSubsystem::FindGraphNodes(UBehaviorTree* BehaviorTree, EBehaviorTreeSearchType SearchType
	, const FString& SearchText)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = FindGraph(BehaviorTree);
	if (!Graph)
	{
		return {};
	}
	TArray<FString> Tokens;
	SearchText.ParseIntoArray(Tokens, TEXT(" "), /*InCullEmpty*/true);
	if (Tokens.IsEmpty())
	{
		Raise(TEXT("SearchText holds no words to search for."));
		return {};
	}

	TArray<UEdGraphNode*> Result;
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (!Node)
		{
			continue;
		}
		UBehaviorTreeGraphNode* BTNode = Cast<UBehaviorTreeGraphNode>(Node);
		if (UE::BehaviorTreeScripting::Private::StringMatchesSearchTokens(Tokens
				, UE::BehaviorTreeScripting::Private::GetNodeSearchString(*Node, Node->GetNodeTitle(ENodeTitleType::ListView).ToString()))
			|| (BTNode && UE::BehaviorTreeScripting::Private::InstancePropertyMatchesSearchTokens(Tokens, SearchType, BTNode->NodeInstance)))
		{
			Result.Add(Node);
		}
		if (!BTNode)
		{
			continue;
		}
		for (const TArray<TObjectPtr<UBehaviorTreeGraphNode>>* Bucket : { &BTNode->Decorators, &BTNode->Services })
		{
			for (UBehaviorTreeGraphNode* Subnode : *Bucket)
			{
				if (Subnode && BehaviorTreeSubnodeMatches(Tokens, SearchType, *Subnode))
				{
					Result.Add(Subnode);
				}
			}
		}
	}
	return Result;
}

// ------------------------------------------------------------------ //
// Layout
// ------------------------------------------------------------------ //

void UBehaviorTreeEditingSubsystem::AutoArrange(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!BehaviorTree)
	{
		Raise(TEXT("BehaviorTree is null."));
		return;
	}
	// before GetOrCreateGraph, which creates the graph for a tree never opened in the editor
	if (!CheckWritable(BehaviorTree) || !CheckNotSimulating())
	{
		return;
	}
	if (!CheckNoUnwrappedRoot(*BehaviorTree))
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("AutoArrange", "Auto Arrange Behavior Tree"));
	UBehaviorTreeGraph* Graph = GetOrCreateGraph(BehaviorTree);
	if (!Graph)
	{
		return;
	}
	if (!FindRoot(*Graph))
	{
		Raise(FString::Printf(TEXT("The graph of %s has no root node; nothing to arrange."), *BehaviorTree->GetName()));
		return;
	}
	Graph->Modify();
	BehaviorTree->Modify();
	UE::BehaviorTreeScripting::ArrangeNodes(*Graph, &UE::BehaviorTreeScripting::MeasureNodeSize);
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

// ------------------------------------------------------------------ //
// Execution index
// ------------------------------------------------------------------ //

int32 UBehaviorTreeEditingSubsystem::GetExecutionIndex(UBTNode* NodeInstance)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraphNode* GraphNode = GetGraphNode(NodeInstance);
	UBehaviorTreeGraph* Graph = GraphNode ? GetOwningGraph(GraphNode, TEXT("NodeInstance")) : nullptr;
	if (!Graph)
	{
		return INDEX_NONE;
	}
	UBehaviorTreeGraphNode* Owner = IsSubnode(*GraphNode) ? FindSubnodeOwner(*Graph, *GraphNode) : GraphNode;
	if (Owner && Owner != GraphNode && Owner->Decorators.Contains(GraphNode) && IsRootComposite(*Owner, *Graph))
	{
		Raise(FString::Printf(TEXT("%s is a root-level decorator; root-level decorators have no execution index."), *NodeLabel(GraphNode)));
		return INDEX_NONE;
	}
	// numbered from the current graph: the instances carry no indices on a tree loaded this session
	const TMap<const UBTNode*, int32> Indices = UE::BehaviorTreeScripting::ComputeExecutionIndices(*Graph);
	if (const int32* Found = Indices.Find(NodeInstance))
	{
		return *Found;
	}
	const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(GraphNode);
	const UBTNode* OwnerInstance = Owner ? Cast<UBTNode>(Owner->NodeInstance) : nullptr;
	if (Composite && Composite->NodeInstance != NodeInstance && OwnerInstance && Indices.Contains(OwnerInstance))
	{
		Raise(FString::Printf(TEXT("%s is not connected to its composite decorator's output; it has no execution index.")
			, *NodeInstance->GetNodeName()));
		return INDEX_NONE;
	}
	Raise(FString::Printf(TEXT("%s is not connected to the root; it has no execution index."), *NodeLabel(GraphNode)));
	return INDEX_NONE;
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::FindGraphNodeByExecutionIndex(UBehaviorTree* BehaviorTree, int32 ExecutionIndex)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetGraph(BehaviorTree);
	if (!Graph)
	{
		return nullptr;
	}
	if (ExecutionIndex < 0 || ExecutionIndex >= MAX_uint16)
	{
		Raise(FString::Printf(TEXT("%d is not an execution index; the compiled tree numbers nodes from 0 below %d."), ExecutionIndex, MAX_uint16));
		return nullptr;
	}
	const TMap<const UBTNode*, int32> Indices = UE::BehaviorTreeScripting::ComputeExecutionIndices(*Graph);
	auto Carries = [ExecutionIndex, &Indices](const UBehaviorTreeGraphNode* Candidate)
	{
		const UBTNode* Instance = Candidate ? Cast<UBTNode>(Candidate->NodeInstance) : nullptr;
		return Instance && Indices.FindRef(Instance, INDEX_NONE) == ExecutionIndex;
	};
	for (UEdGraphNode* EdNode : Graph->Nodes)
	{
		UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(EdNode);
		if (!Node)
		{
			continue;
		}
		const UBTNode* Instance = Cast<UBTNode>(Node->NodeInstance);
		if (!Instance || !Indices.Contains(Instance))
		{
			continue;
		}
		if (Carries(Node))
		{
			return Node;
		}
		// root-level decorators have no entry in the map, so the root composite's decorators are not searched
		if (!IsRootComposite(*Node, *Graph))
		{
			for (UAIGraphNode* SubNode : Node->Decorators)
			{
				UBehaviorTreeGraphNode* Decorator = Cast<UBehaviorTreeGraphNode>(SubNode);
				if (Carries(Decorator))
				{
					return Decorator;
				}
				// a composite decorator has no instance of its own; its conditions carry the indices (the cached First/Last range
				// is not reset when the conditions go, so it is not trusted)
				if (const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(Decorator))
				{
					TArray<UBTDecorator*> Conditions;
					TArray<FBTDecoratorLogic> Operations;
					Composite->CollectDecoratorData(Conditions, Operations);
					for (const UBTDecorator* Condition : Conditions)
					{
						if (Condition && Indices.FindRef(Condition, INDEX_NONE) == ExecutionIndex)
						{
							return Decorator;
						}
					}
				}
			}
		}
		for (UAIGraphNode* SubNode : Node->Services)
		{
			UBehaviorTreeGraphNode* Service = Cast<UBehaviorTreeGraphNode>(SubNode);
			if (Carries(Service))
			{
				return Service;
			}
		}
	}
	return nullptr;
}

// ------------------------------------------------------------------ //
// Problems and Blackboard key rebinding
// ------------------------------------------------------------------ //

// Read-only copies, so the engine's save and compile paths stay untouched: the key tests and rebinding of
// FBlackboardKeySelector::PreSave and FBlackboardKeySelector::InitSelection (AIModule BehaviorTreeTypes.cpp),
// FValueOrBlackboardKeyBase::PreSave (ValueOrBBKey.cpp) and their property walk in UBTNode::PreSave (BTNode.cpp); the error badge
// of UpdateAIGraphNodeErrorMessage (AIGraph.cpp) with UBehaviorTreeGraphNode::UpdateErrorMessage; and
// UBlackboardComponent::IsCompatibleWith (BlackboardComponent.cpp). They decide as those do without writing anything, so a change
// there must be mirrored here.
namespace UE::BehaviorTreeEditing::Private
{
	FString KeyTypeName(const UBlackboardKeyType* KeyType)
	{
		return KeyType ? KeyType->GetClass()->GetName() : FString(TEXT("untyped"));
	}

	// a key selector's filter as both its PreSave and InitSelection apply it: no filter accepts every key
	bool SelectorAccepts(const FBlackboardKeySelector& Selector, const UBlackboardKeyType* KeyType)
	{
		if (Selector.AllowedTypes.IsEmpty())
		{
			return true;
		}
		for (UBlackboardKeyType* Allowed : Selector.AllowedTypes)
		{
			// the engine dereferences both without a check; a null one accepts nothing here
			if (KeyType && Allowed && KeyType->IsAllowedByFilter(Allowed))
			{
				return true;
			}
		}
		return false;
	}

	// bNoneIsAllowedValue is protected and has no getter
	bool IsNoneAllowed(const FBlackboardKeySelector& Selector)
	{
		const FBoolProperty* Property = FindFProperty<FBoolProperty>(FBlackboardKeySelector::StaticStruct(), TEXT("bNoneIsAllowedValue"));
		return ensureMsgf(Property, TEXT("FBlackboardKeySelector::bNoneIsAllowedValue is no longer a reflected bool"))
			&& Property->GetPropertyValue_InContainer(&Selector);
	}

	// why Key fails a property, or unset when the blackboard holds it with a type the property accepts
	TOptional<FString> FindKeyFault(FName Key, const UBlackboardData& Blackboard, TFunctionRef<bool(const UBlackboardKeyType*)> Accepts)
	{
		const FBlackboard::FKey Id = Blackboard.GetKeyID(Key);
		const FBlackboardEntry* Entry = Id != FBlackboard::InvalidKey ? Blackboard.GetKey(Id) : nullptr;
		if (!Entry)
		{
			return FString::Printf(TEXT("key %s does not exist in blackboard %s"), *Key.ToString(), *Blackboard.GetName());
		}
		if (Accepts(Entry->KeyType))
		{
			return {};
		}
		return FString::Printf(TEXT("key %s in blackboard %s is a %s key, a type the property does not accept")
			, *Key.ToString(), *Blackboard.GetName(), *KeyTypeName(Entry->KeyType));
	}

	// InitSelection: the inner break leaves only the key loop, so the last blackboard up the chain with a match wins, and with no
	// match the selection stays as it is
	FName FindInitialSelection(const FBlackboardKeySelector& Selector, const UBlackboardData& Blackboard)
	{
		FName Selected = Selector.SelectedKeyName;
		TSet<const UBlackboardData*> Visited;
		for (const UBlackboardData* It = &Blackboard; It && !Visited.Contains(It); It = It->Parent)
		{
			Visited.Add(It);
			for (const FBlackboardEntry& Entry : It->Keys)
			{
				if (Entry.KeyType && SelectorAccepts(Selector, Entry.KeyType))
				{
					Selected = Entry.EntryName;
					break;
				}
			}
		}
		return Selected;
	}

	/** A blackboard key property of a node instance whose key fails the blackboard, as UBTNode::PreSave finds it. */
	struct FKeyFault
	{
		FName Property;
		FName Key;
		FString Fault;
		/** The key selector, null for an FValueOrBlackboardKey property. */
		const FBlackboardKeySelector* Selector = nullptr;
	};

	// UBTNode::PreSave's walk: top-level struct properties of the instance's class, element 0 of a static array only
	void ForEachKeyFault(const UBTNode& Instance, const UBlackboardData& Blackboard, TFunctionRef<void(const FKeyFault&)> Visit)
	{
		for (TFieldIterator<FStructProperty> It(Instance.GetClass()); It; ++It)
		{
			const UScriptStruct* Struct = It->Struct;
			if (!Struct)
			{
				continue;
			}
			if (Struct->IsChildOf(FValueOrBlackboardKeyBase::StaticStruct()))
			{
				const FValueOrBlackboardKeyBase* Value = It->ContainerPtrToValuePtr<FValueOrBlackboardKeyBase>(&Instance);
				if (Value && !Value->GetKey().IsNone())
				{
					const TOptional<FString> Fault = FindKeyFault(Value->GetKey(), Blackboard
						, [Value](const UBlackboardKeyType* KeyType) { return Value->IsCompatibleType(KeyType); });
					if (Fault)
					{
						Visit(FKeyFault{ It->GetFName(), Value->GetKey(), *Fault, nullptr });
					}
				}
			}
			else if (Struct->IsChildOf(FBlackboardKeySelector::StaticStruct()))
			{
				const FBlackboardKeySelector* Selector = It->ContainerPtrToValuePtr<FBlackboardKeySelector>(&Instance);
				if (Selector && !Selector->SelectedKeyName.IsNone())
				{
					const TOptional<FString> Fault = FindKeyFault(Selector->SelectedKeyName, Blackboard
						, [Selector](const UBlackboardKeyType* KeyType) { return SelectorAccepts(*Selector, KeyType); });
					if (Fault)
					{
						Visit(FKeyFault{ It->GetFName(), Selector->SelectedKeyName, *Fault, Selector });
					}
				}
			}
		}
	}

	// key selectors left at None that do not accept None; PreSave leaves them, though the BT editor's Save compiles first and fills them
	void ForEachUnsetKeySelector(const UBTNode& Instance, TFunctionRef<void(FName Property)> Visit)
	{
		for (TFieldIterator<FStructProperty> It(Instance.GetClass()); It; ++It)
		{
			if (It->Struct && It->Struct->IsChildOf(FBlackboardKeySelector::StaticStruct()))
			{
				const FBlackboardKeySelector* Selector = It->ContainerPtrToValuePtr<FBlackboardKeySelector>(&Instance);
				if (Selector && Selector->SelectedKeyName.IsNone() && !IsNoneAllowed(*Selector))
				{
					Visit(It->GetFName());
				}
			}
		}
	}

	// UBlackboardComponent::IsCompatibleWith, the tree's blackboard standing for the component's
	bool CanRunSubtreeBlackboard(const UBlackboardData& TreeBlackboard, const UBlackboardData& SubtreeBlackboard)
	{
		TSet<const UBlackboardData*> Visited;
		for (const UBlackboardData* It = &TreeBlackboard; It && !Visited.Contains(It); It = It->Parent)
		{
			Visited.Add(It);
			if (It == &SubtreeBlackboard || It->Keys == SubtreeBlackboard.Keys)
			{
				return true;
			}
		}
		return false;
	}

	/** Collects GetNodeProblems' entries for one tree. */
	struct FProblemCollector
	{
		const UBehaviorTree& Tree;
		const UBehaviorTreeGraph& Graph;
		/** The nodes the root reaches through output links, stopping at a node without an instance, as the compile does. */
		TSet<const UEdGraphNode*> Connected;
		TArray<FBehaviorTreeNodeProblem> Problems;

		FProblemCollector(const UBehaviorTree& InTree, const UBehaviorTreeGraph& InGraph)
			: Tree(InTree)
			, Graph(InGraph)
		{
			TArray<const UEdGraphNode*> Stack;
			if (const UBehaviorTreeGraphNode_Root* Root = FindRoot(Graph))
			{
				Stack.Add(Root);
			}
			while (!Stack.IsEmpty())
			{
				const UEdGraphNode* Node = Stack.Pop();
				if (!Node || Connected.Contains(Node))
				{
					continue;
				}
				Connected.Add(Node);
				const UAIGraphNode* AINode = Cast<UAIGraphNode>(Node);
				if (AINode && !AINode->NodeInstance && !AINode->IsA<UBehaviorTreeGraphNode_Root>())
				{
					continue;
				}
				for (const UEdGraphPin* Pin : Node->Pins)
				{
					if (Pin && Pin->Direction == EGPD_Output)
					{
						for (const UEdGraphPin* Linked : Pin->LinkedTo)
						{
							Stack.Add(Linked ? Linked->GetOwningNode() : nullptr);
						}
					}
				}
			}
		}

		void Add(UEdGraphNode* GraphNode, UObject* Instance, EBehaviorTreeNodeProblemKind Kind, const FString& Message)
		{
			FBehaviorTreeNodeProblem& Problem = Problems.AddDefaulted_GetRef();
			Problem.GraphNode = GraphNode;
			Problem.NodeInstance = Cast<UBTNode>(Instance);
			Problem.Kind = Kind;
			Problem.Message = Message;
		}

		// the error badge: an unknown or deprecated class, else the instance's own error
		void CheckClassAndError(UEdGraphNode& GraphNode, UObject* Instance, const FGraphNodeClassData& ClassData)
		{
			if (!Instance)
			{
				FString StoredClassName = ClassData.GetClassName();
				StoredClassName.RemoveFromEnd(TEXT("_C"));
				// the editor colours any node without an instance as an error, but writes a message only when a class is recorded
				Add(&GraphNode, nullptr, EBehaviorTreeNodeProblemKind::UnknownClass, StoredClassName.IsEmpty()
					? FString::Printf(TEXT("The node has no instance and records no class. Referenced by %s"), *GraphNode.GetFullName())
					: FString::Printf(TEXT("%s class missing. Referenced by %s"), *StoredClassName, *GraphNode.GetFullName()));
				return;
			}
			FString Deprecation = FGraphNodeClassHelper::GetDeprecationMessage(Instance->GetClass());
			if (Deprecation.IsEmpty())
			{
				Deprecation = ClassData.GetDeprecatedMessage();
			}
			if (!Deprecation.IsEmpty())
			{
				Add(&GraphNode, Instance, EBehaviorTreeNodeProblemKind::DeprecatedClass, Deprecation);
				return;
			}
			if (const UBTNode* BTInstance = Cast<UBTNode>(Instance))
			{
				const FString Error = BTInstance->GetErrorMessage();
				if (!Error.IsEmpty())
				{
					Add(&GraphNode, Instance, EBehaviorTreeNodeProblemKind::NodeError, Error);
				}
			}
		}

		// an injected copy is tested as the save tests it, against the blackboard of the tree it was copied into; its unset keys are its subtree's
		void CheckKeys(UEdGraphNode& GraphNode, UObject* Instance, bool bInjected = false)
		{
			UBTNode* BTInstance = Cast<UBTNode>(Instance);
			if (!BTInstance)
			{
				return;
			}
			if (bInjected)
			{
				if (const UBlackboardData* Blackboard = BTInstance->GetBlackboardAsset())
				{
					ForEachKeyFault(*BTInstance, *Blackboard, [this, &GraphNode, BTInstance](const FKeyFault& Fault)
					{
						Add(&GraphNode, BTInstance, EBehaviorTreeNodeProblemKind::InvalidBlackboardKey
							, FString::Printf(TEXT("%s: %s; the save rebinds this injected copy."), *Fault.Property.ToString(), *Fault.Fault));
					});
				}
				return;
			}
			ForEachUnsetKeySelector(*BTInstance, [this, &GraphNode, BTInstance](FName Property)
			{
				Add(&GraphNode, BTInstance, EBehaviorTreeNodeProblemKind::InvalidBlackboardKey
					, FString::Printf(TEXT("%s: no key is selected, and the property does not accept None."), *Property.ToString()));
			});
			if (const UBlackboardData* Blackboard = Tree.BlackboardAsset)
			{
				ForEachKeyFault(*BTInstance, *Blackboard, [this, &GraphNode, BTInstance](const FKeyFault& Fault)
				{
					Add(&GraphNode, BTInstance, EBehaviorTreeNodeProblemKind::InvalidBlackboardKey
						, FString::Printf(TEXT("%s: %s."), *Fault.Property.ToString(), *Fault.Fault));
				});
			}
		}

		// an injected decorator is flagged by the compile but never clamped, so only a decorator of this tree's own is changed by the next compile
		void CheckAbortMode(UEdGraphNode& GraphNode, UBTDecorator* Decorator, bool bInjected)
		{
			if (!Decorator || Decorator->IsFlowAbortModeValid())
			{
				return;
			}
			const UEnum* ModeEnum = StaticEnum<EBTFlowAbortMode::Type>();
			TArray<FString> Names;
			for (const TEnumAsByte<EBTFlowAbortMode::Type> Valid : Decorator->GetValidFlowAbortModes())
			{
				Names.Add(ModeEnum->GetNameStringByValue(Valid.GetValue()));
			}
			const UBTCompositeNode* Parent = Decorator->GetParentNode();
			Add(&GraphNode, Decorator, EBehaviorTreeNodeProblemKind::InvalidObserverSetup
				, FString::Printf(TEXT("Observer aborts %s is not allowed under %s; valid modes: %s.%s")
					, *ModeEnum->GetNameStringByValue(Decorator->GetFlowAbortMode())
					, Parent ? *Parent->GetNodeName() : TEXT("no parent composite")
					, Names.IsEmpty() ? TEXT("none") : *FString::Join(Names, TEXT(", "))
					, bInjected ? TEXT(" Edit it in the subtree it is injected from.") : TEXT(" The next compile changes it.")));
		}

		void CheckCompositeDecorator(UBehaviorTreeGraphNode_CompositeDecorator& Composite, bool bCheckAbortModes)
		{
			const UBehaviorTreeDecoratorGraph* LogicGraph = Cast<UBehaviorTreeDecoratorGraph>(Composite.GetBoundGraph());
			if (!LogicGraph)
			{
				return;
			}
			// what reaches the output node, as UBehaviorTreeDecoratorGraph::CollectDecoratorData walks it: from the first sink, through the
			// first link of each input pin
			TSet<const UEdGraphNode*> Reached;
			TArray<const UEdGraphNode*> Stack;
			for (const UEdGraphNode* Node : LogicGraph->Nodes)
			{
				const UBehaviorTreeDecoratorGraphNode_Logic* Logic = Cast<UBehaviorTreeDecoratorGraphNode_Logic>(Node);
				if (Logic && Logic->LogicMode == EDecoratorLogicMode::Sink)
				{
					Stack.Add(Logic);
					break;
				}
			}
			while (!Stack.IsEmpty())
			{
				const UEdGraphNode* Node = Stack.Pop();
				if (!Node || Reached.Contains(Node))
				{
					continue;
				}
				Reached.Add(Node);
				for (const UEdGraphPin* Pin : Node->Pins)
				{
					if (Pin && Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0 && Pin->LinkedTo[0])
					{
						Stack.Add(Pin->LinkedTo[0]->GetOwningNode());
					}
				}
			}
			for (UEdGraphNode* Node : LogicGraph->Nodes)
			{
				UBehaviorTreeDecoratorGraphNode_Decorator* Condition = Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(Node);
				if (!Condition)
				{
					continue;
				}
				const bool bReached = Reached.Contains(Condition);
				if (!Composite.bInjectedNode)
				{
					CheckClassAndError(*Condition, Condition->NodeInstance, Condition->ClassData);
					CheckKeys(*Condition, Condition->NodeInstance);
					if (!bReached)
					{
						Add(Condition, Condition->NodeInstance, EBehaviorTreeNodeProblemKind::Disconnected
							, TEXT("The condition is not connected to its composite decorator's output, so it does not compile."));
					}
				}
				else
				{
					CheckKeys(*Condition, Condition->NodeInstance, /*bInjected*/true);
				}
				if (bCheckAbortModes && bReached)
				{
					CheckAbortMode(*Condition, Cast<UBTDecorator>(Condition->NodeInstance), Composite.bInjectedNode);
				}
			}
		}

		void CheckSubnode(UBehaviorTreeGraphNode& Subnode, bool bCheckAbortModes)
		{
			if (UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(&Subnode))
			{
				CheckCompositeDecorator(*Composite, bCheckAbortModes);
				return;
			}
			if (!Subnode.bInjectedNode)
			{
				CheckClassAndError(Subnode, Subnode.NodeInstance, Subnode.ClassData);
			}
			CheckKeys(Subnode, Subnode.NodeInstance, Subnode.bInjectedNode);
			if (bCheckAbortModes)
			{
				CheckAbortMode(Subnode, Cast<UBTDecorator>(Subnode.NodeInstance), Subnode.bInjectedNode);
			}
		}

		void CheckSubtree(UBehaviorTreeGraphNode& Node)
		{
			const UBTTask_RunBehavior* Run = Cast<UBTTask_RunBehavior>(Node.NodeInstance);
			const UBehaviorTree* Subtree = Run ? Run->GetSubtreeAsset() : nullptr;
			const UBlackboardData* SubtreeBlackboard = Subtree ? Subtree->BlackboardAsset.Get() : nullptr;
			// the runtime runs a subtree without a blackboard, and a tree without one gives the component none to test against
			if (!SubtreeBlackboard || !Tree.BlackboardAsset || CanRunSubtreeBlackboard(*Tree.BlackboardAsset, *SubtreeBlackboard))
			{
				return;
			}
			Add(&Node, Node.NodeInstance, EBehaviorTreeNodeProblemKind::SubtreeBlackboardIncompatible
				, FString::Printf(TEXT("Subtree %s uses blackboard %s, which %s cannot run: it is neither that blackboard nor one of its parents, and has the same keys as none of them.")
					, *Subtree->GetName(), *SubtreeBlackboard->GetName(), *Tree.BlackboardAsset->GetName()));
		}

		void CheckNode(UBehaviorTreeGraphNode& Node)
		{
			CheckClassAndError(Node, Node.NodeInstance, Node.ClassData);
			CheckKeys(Node, Node.NodeInstance);
			const bool bConnected = Connected.Contains(&Node);
			if (!bConnected)
			{
				Add(&Node, Node.NodeInstance, EBehaviorTreeNodeProblemKind::Disconnected
					, TEXT("The node is not connected to the root, so it does not compile."));
			}
			CheckSubtree(Node);
			// root-level decorators compile without a parent composite, and the editor never flags their abort mode
			// the compile skips the decorators of a node without an instance, so it neither clamps nor flags theirs
			const bool bCheckAbortModes = bConnected && Node.NodeInstance && !IsRootComposite(Node, Graph);
			for (UBehaviorTreeGraphNode* Decorator : Node.Decorators)
			{
				if (Decorator)
				{
					CheckSubnode(*Decorator, bCheckAbortModes);
				}
			}
			for (UBehaviorTreeGraphNode* Service : Node.Services)
			{
				if (Service)
				{
					CheckSubnode(*Service, /*bCheckAbortModes*/false);
				}
			}
		}
	};

	// a save routes PreSave to every object of the package that FSaveContext finds saveable: neither it nor an outer is transient,
	// garbage or of an abstract, deprecated or replaced class
	bool IsSavedWithPackage(const UObject& Object, const UPackage& Package)
	{
		for (const UObject* It = &Object; It && It != &Package; It = It->GetOuter())
		{
			if (!IsValid(It) || It->HasAnyFlags(RF_Transient)
				|| (!It->HasAnyFlags(RF_ClassDefaultObject) && It->GetClass()->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)))
			{
				return false;
			}
		}
		return true;
	}

	void AddRebindings(const UBTNode& Instance, TArray<FBehaviorTreeKeyRebinding>& Out)
	{
		const UBlackboardData* Blackboard = Instance.GetBlackboardAsset();
		if (!Blackboard)
		{
			return;
		}
		ForEachKeyFault(Instance, *Blackboard, [&Instance, Blackboard, &Out](const FKeyFault& Fault)
		{
			FBehaviorTreeKeyRebinding& Rebinding = Out.AddDefaulted_GetRef();
			Rebinding.NodeInstance = const_cast<UBTNode*>(&Instance);
			Rebinding.SelectorProperty = Fault.Property;
			Rebinding.PreviousKey = Fault.Key;
			// PreSave picks another key when None is allowed and resets to None when it is not, the reverse of its log text
			if (Fault.Selector && IsNoneAllowed(*Fault.Selector))
			{
				Rebinding.NewKey = FindInitialSelection(*Fault.Selector, *Blackboard);
				Rebinding.Reason = Rebinding.NewKey == Fault.Key
					? FString::Printf(TEXT("The %s; no key of an accepted type exists, so the save keeps the key and warns again on every save."), *Fault.Fault)
					: FString::Printf(TEXT("The %s; the save moves the selector to %s."), *Fault.Fault, *Rebinding.NewKey.ToString());
			}
			else
			{
				Rebinding.NewKey = NAME_None;
				Rebinding.Reason = FString::Printf(TEXT("The %s; the save resets the property to None."), *Fault.Fault);
			}
		});
	}
} // namespace UE::BehaviorTreeEditing::Private

TArray<FBehaviorTreeNodeProblem> UBehaviorTreeEditingSubsystem::GetNodeProblems(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	const UBehaviorTreeGraph* Graph = FindGraph(BehaviorTree);
	if (!Graph)
	{
		return {};
	}
	FProblemCollector Collector(*BehaviorTree, *Graph);
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		UBehaviorTreeGraphNode* BTNode = Cast<UBehaviorTreeGraphNode>(Node);
		if (BTNode && !BTNode->IsA<UBehaviorTreeGraphNode_Root>())
		{
			Collector.CheckNode(*BTNode);
		}
	}
	return MoveTemp(Collector.Problems);
}

TArray<FBehaviorTreeKeyRebinding> UBehaviorTreeEditingSubsystem::PreviewBlackboardKeyRebindings(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!BehaviorTree)
	{
		Raise(TEXT("BehaviorTree is null."));
		return {};
	}
	const UPackage* Package = BehaviorTree->GetPackage();
	// a tree in a transient package is never saved, and the package holds every other transient object
	if (Package->HasAnyFlags(RF_Transient))
	{
		return {};
	}
	TArray<UObject*> Objects;
	GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
	TSet<const UBTNode*> Saved;
	for (const UObject* Object : Objects)
	{
		const UBTNode* Instance = Cast<UBTNode>(Object);
		if (Instance && IsSavedWithPackage(*Instance, *Package))
		{
			Saved.Add(Instance);
		}
	}

	// graph nodes first, in the graph's node order as GetNodeProblems lists them, then the package's other node instances
	TArray<const UBTNode*> Ordered;
	Ordered.Reserve(Saved.Num());
	auto Take = [&Saved, &Ordered](const UObject* Instance)
	{
		const UBTNode* BTInstance = Cast<UBTNode>(Instance);
		if (BTInstance && Saved.Remove(BTInstance) > 0)
		{
			Ordered.Add(BTInstance);
		}
	};
	if (const UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(BehaviorTree->BTGraph))
	{
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			const UBehaviorTreeGraphNode* BTNode = Cast<UBehaviorTreeGraphNode>(Node);
			if (!BTNode)
			{
				continue;
			}
			Take(BTNode->NodeInstance);
			for (const TArray<TObjectPtr<UBehaviorTreeGraphNode>>* Bucket : { &BTNode->Decorators, &BTNode->Services })
			{
				for (const UBehaviorTreeGraphNode* Subnode : *Bucket)
				{
					const UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(Subnode);
					const UEdGraph* LogicGraph = Composite ? Composite->GetBoundGraph() : nullptr;
					if (Subnode)
					{
						Take(Subnode->NodeInstance);
					}
					if (!LogicGraph)
					{
						continue;
					}
					for (const UEdGraphNode* Inner : LogicGraph->Nodes)
					{
						if (const UBehaviorTreeDecoratorGraphNode_Decorator* Condition = Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(Inner))
						{
							Take(Condition->NodeInstance);
						}
					}
				}
			}
		}
	}
	TArray<const UBTNode*> Rest = Saved.Array();
	Algo::SortBy(Rest, [](const UBTNode* Instance) { return Instance->GetPathName(); });
	Ordered.Append(Rest);

	TArray<FBehaviorTreeKeyRebinding> Result;
	for (const UBTNode* Instance : Ordered)
	{
		AddRebindings(*Instance, Result);
	}
	return Result;
}

// ------------------------------------------------------------------ //
// Structure
// ------------------------------------------------------------------ //

FBehaviorTreeConnectionCheck UBehaviorTreeEditingSubsystem::CanConnectNodes(
	UBehaviorTreeGraphNode* Parent, UBehaviorTreeGraphNode* Child, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	FBehaviorTreeConnectionCheck Result;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Parent, TEXT("Parent"));
	if (!Graph || !GetOwningGraph(Child, TEXT("Child")))
	{
		return Result;
	}
	if (Child->GetOuter() != Graph)
	{
		Raise(FString::Printf(TEXT("%s and %s belong to different graphs; a link needs both nodes in the same tree.")
			, *NodeLabel(Parent), *NodeLabel(Child)));
		return Result;
	}
	UEdGraphPin* ParentOut = GetOutputPin(*Parent, OutputPin);
	if (!ParentOut)
	{
		return Result;
	}
	UEdGraphPin* ChildIn = GetInputPin(*Child);
	if (!ChildIn)
	{
		Raise(FString::Printf(TEXT("%s has no input pin; only composites and tasks can hang under a parent."), *NodeLabel(Child)));
		return Result;
	}
	if (!FBehaviorTreeDebugger::IsPIENotSimulating())
	{
		Result.Reason = PIERefusal;
		return Result;
	}

	const FConnectionVerdict Verdict = EvaluateConnection(*Graph->GetSchema(), *ParentOut, *ChildIn);
	Result.bParentSlotOccupied = Verdict.bParentSlotOccupied;
	Result.bChildAlreadyParented = Verdict.bChildAlreadyParented;
	Result.bAllowed = Verdict.bSchemaAllows && !Verdict.bParentSlotOccupied;
	if (!Verdict.bSchemaAllows)
	{
		Result.Reason = Verdict.SchemaReason;
	}
	else if (Verdict.bParentSlotOccupied)
	{
		Result.Reason = OccupiedReason(*Parent, *ParentOut, Verdict.Occupant);
	}
	return Result;
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddComposite(
	UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTCompositeNode> CompositeClass, int32 Index, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return AddChild(Parent, *CompositeClass, *UBTCompositeNode::StaticClass(), Index, OutputPin);
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddTask(
	UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTTaskNode> TaskClass, int32 Index, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return AddChild(Parent, *TaskClass, *UBTTaskNode::StaticClass(), Index, OutputPin);
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddRootComposite(UBehaviorTree* BehaviorTree, TSubclassOf<UBTCompositeNode> CompositeClass)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!BehaviorTree)
	{
		Raise(TEXT("BehaviorTree is null."));
		return nullptr;
	}
	// before GetOrCreateGraph, which creates the graph for a tree never opened in the editor
	if (!CheckWritable(BehaviorTree) || !CheckNoUnwrappedRoot(*BehaviorTree) || !CheckNotSimulating()
		|| !CheckPlaceable(*CompositeClass, *UBTCompositeNode::StaticClass()))
	{
		return nullptr;
	}
	const FScopedTransaction Transaction(LOCTEXT("AddRootComposite", "Add Root Composite"));
	UBehaviorTreeGraph* Graph = GetOrCreateGraph(BehaviorTree);
	if (!Graph)
	{
		return nullptr;
	}
	UBehaviorTreeGraphNode* Root = FindRoot(*Graph);
	if (!Root)
	{
		Raise(FString::Printf(TEXT("The graph of %s has no root node."), *BehaviorTree->GetName()));
		return nullptr;
	}
	const TArray<UBehaviorTreeGraphNode*> Existing = GetChildGraphNodes(Root, 0);
	if (Existing.Num() > 0)
	{
		Raise(FString::Printf(TEXT("%s already has a root composite (%s); remove it with RemoveGraphNode first.")
			, *BehaviorTree->GetName(), *NodeLabel(Existing[0])));
		return nullptr;
	}
	return AddChild(Root, *CompositeClass, *UBTCompositeNode::StaticClass(), /*Index*/0, /*OutputPin*/0);
}

void UBehaviorTreeEditingSubsystem::MoveGraphNode(UBehaviorTreeGraphNode* Parent, UBehaviorTreeGraphNode* Child, int32 NewIndex)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Parent, TEXT("Parent"));
	if (!Graph || !GetOwningGraph(Child, TEXT("Child")) || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	UEdGraphPin* ParentOut = FindLinkingPin(*Parent, *Child);
	if (!ParentOut)
	{
		Raise(FString::Printf(TEXT("%s is not a child of %s."), *NodeLabel(Child), *NodeLabel(Parent)));
		return;
	}
	TArray<UBehaviorTreeGraphNode*> Siblings = GetLinkedChildren(*ParentOut);
	// a no-op only when the pin's link order, which the last compile left, already is the X order with the child at Target;
	// a position set outside this subsystem leaves the two apart, and then the move has a recompile to do
	TArray<UBehaviorTreeGraphNode*> Compiled;
	for (const UEdGraphPin* Linked : ParentOut->LinkedTo)
	{
		Compiled.Add(Linked ? Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode()) : nullptr);
	}
	const bool bOrdersAgree = Compiled == Siblings;
	Siblings.RemoveSingle(Child);
	const int32 Target = NewIndex < 0 ? Siblings.Num() : FMath::Min(NewIndex, Siblings.Num());
	if (bOrdersAgree && Target == Compiled.IndexOfByKey(Child))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveNode", "Move Behavior Tree Node"));
	Graph->Modify();
	Parent->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	for (UBehaviorTreeGraphNode* Sibling : Siblings)
	{
		Sibling->Modify();
	}
	Child->Modify();
	Child->NodePosX = ComputeChildXPosition(*Parent, Siblings, Target);
	Graph->RebuildChildOrder(Parent);
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

void UBehaviorTreeEditingSubsystem::RemoveGraphNode(UBehaviorTreeGraphNode* Node)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Node, TEXT("Node"));
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	if (!CheckStructuralNode(*Node, *Graph, TEXT("removed")))
	{
		return;
	}

	TArray<UBehaviorTreeGraphNode*> Branch;
	CollectBranch(*Node, Branch);

	const FScopedTransaction Transaction(LOCTEXT("RemoveNode", "Remove Behavior Tree Node"));
	Graph->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	for (UBehaviorTreeGraphNode* BranchNode : Branch)
	{
		BranchNode->Modify();
		BranchNode->DestroyNode();
	}
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

void UBehaviorTreeEditingSubsystem::ReparentNode(UBehaviorTreeGraphNode* Node, UBehaviorTreeGraphNode* NewParent, int32 Index, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Node, TEXT("Node"));
	if (!Graph || !GetOwningGraph(NewParent, TEXT("NewParent")) || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	if (NewParent->GetOuter() != Graph)
	{
		Raise(FString::Printf(TEXT("%s and %s belong to different graphs; a node only moves within its own tree.")
			, *NodeLabel(Node), *NodeLabel(NewParent)));
		return;
	}
	if (!CheckStructuralNode(*Node, *Graph, TEXT("moved")))
	{
		return;
	}
	UBehaviorTreeGraphNode* OldParent = nullptr;
	UEdGraphPin* OldOut = FindParentPin(*Node, OldParent);
	UEdGraphPin* NewOut = GetOutputPin(*NewParent, OutputPin);
	if (!NewOut)
	{
		return;
	}
	UEdGraphPin* NodeIn = GetInputPin(*Node);
	if (!NodeIn)
	{
		Raise(FString::Printf(TEXT("%s has no input pin."), *NodeLabel(Node)));
		return;
	}
	const FConnectionVerdict Verdict = EvaluateConnection(*Graph->GetSchema(), *NewOut, *NodeIn);
	if (!Verdict.bSchemaAllows || Verdict.bParentSlotOccupied)
	{
		Raise(Verdict.bSchemaAllows
			? OccupiedReason(*NewParent, *NewOut, Verdict.Occupant)
			: FString::Printf(TEXT("Cannot link %s under %s: %s. CanConnectNodes reports this in advance.")
				, *NodeLabel(Node), *NodeLabel(NewParent), *Verdict.SchemaReason));
		return;
	}
	if (OldOut == NewOut)
	{
		// a reorder under the same pin, which MoveGraphNode also offers; a no-op under the same condition as there
		TArray<UBehaviorTreeGraphNode*> Current = GetLinkedChildren(*NewOut);
		TArray<UBehaviorTreeGraphNode*> Compiled;
		for (const UEdGraphPin* Linked : NewOut->LinkedTo)
		{
			Compiled.Add(Linked ? Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode()) : nullptr);
		}
		const bool bOrdersAgree = Compiled == Current;
		const int32 CurrentIndex = Current.IndexOfByKey(Node);
		Current.RemoveAt(CurrentIndex);
		const int32 TargetIndex = (Index < 0 || Index > Current.Num()) ? Current.Num() : Index;
		if (bOrdersAgree && TargetIndex == CurrentIndex)
		{
			return;
		}
	}
	const FScopedTransaction Transaction(LOCTEXT("ReparentNode", "Reparent Behavior Tree Node"));
	Graph->Modify();
	Node->Modify();
	NewParent->Modify();
	if (OldParent)
	{
		OldParent->Modify();
	}
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	TArray<UBehaviorTreeGraphNode*> Siblings = GetLinkedChildren(*NewOut);
	Siblings.RemoveSingle(Node);
	for (UBehaviorTreeGraphNode* Sibling : Siblings)
	{
		Sibling->Modify();
	}
	if (OldOut)
	{
		OldOut->BreakLinkTo(NodeIn);
	}
	Node->NodePosX = ComputeChildXPosition(*NewParent, Siblings, Index);
	Node->NodePosY = NewParent->NodePosY + ChildYSpacing;
	const bool bLinked = Graph->GetSchema()->TryCreateConnection(NewOut, NodeIn);
	ensureMsgf(bLinked, TEXT("The schema refused to link %s under %s after accepting the same pins."), *NodeLabel(Node), *NodeLabel(NewParent));
	Graph->RebuildChildOrder(NewParent);
	if (OldParent && OldParent != NewParent)
	{
		Graph->RebuildChildOrder(OldParent);
	}
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

void UBehaviorTreeEditingSubsystem::RemoveNodeKeepChildren(UBehaviorTreeGraphNode* Node)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Node, TEXT("Node"));
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating() || !CheckStructuralNode(*Node, *Graph, TEXT("removed")))
	{
		return;
	}
	UBehaviorTreeGraphNode* Parent = nullptr;
	UEdGraphPin* ParentOut = FindParentPin(*Node, Parent);
	if (!ParentOut)
	{
		Raise(FString::Printf(TEXT("%s hangs under no parent; use RemoveGraphNode."), *NodeLabel(Node)));
		return;
	}
	const TArray<UBehaviorTreeGraphNode*> Children = GetAllChildren(*Node);
	if (Children.Num() > 1 && IsSingleLinkPin(*ParentOut))
	{
		Raise(FString::Printf(TEXT("Output pin '%s' of %s takes one link, but %s has %d children; reparent all but one first.")
			, *ParentOut->PinName.ToString(), *NodeLabel(Parent), *NodeLabel(Node), Children.Num()));
		return;
	}
	for (UBehaviorTreeGraphNode* Child : Children)
	{
		const FPinConnectionResponse Response = Graph->GetSchema()->CanCreateConnection(ParentOut, GetInputPin(*Child));
		if (Response.Response == CONNECT_RESPONSE_DISALLOW)
		{
			Raise(FString::Printf(TEXT("Cannot link %s under %s: %s. Reparent it elsewhere first.")
				, *NodeLabel(Child), *NodeLabel(Parent), *Response.Message.ToString()));
			return;
		}
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveNodeKeepChildren", "Remove Behavior Tree Node Keeping Children"));
	Graph->Modify();
	Parent->Modify();
	Node->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	// the children take the removed node's slot, so the sibling list is rewritten with them spliced in
	TArray<UBehaviorTreeGraphNode*> Siblings = GetLinkedChildren(*ParentOut);
	const int32 Slot = Siblings.IndexOfByKey(Node);
	const int32 FirstX = Siblings[0]->NodePosX;
	Siblings.RemoveAt(Slot);
	Siblings.Insert(Children, Slot);
	for (UBehaviorTreeGraphNode* Sibling : Siblings)
	{
		Sibling->Modify();
	}
	UEdGraphPin* NodeIn = GetInputPin(*Node);
	ParentOut->BreakLinkTo(NodeIn);
	for (UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin && Pin->Direction == EGPD_Output)
		{
			Pin->BreakAllPinLinks(/*bNotifyNodes*/false);
		}
	}
	for (UBehaviorTreeGraphNode* Child : Children)
	{
		Child->NodePosY = Parent->NodePosY + ChildYSpacing;
		ParentOut->MakeLinkTo(GetInputPin(*Child));
	}
	AssignChildOrder(Siblings, FirstX);
	Node->DestroyNode();
	Graph->RebuildChildOrder(Parent);
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

// ------------------------------------------------------------------ //
// Subnodes
// ------------------------------------------------------------------ //

FBehaviorTreeAttachCheck UBehaviorTreeEditingSubsystem::CanAttachSubnode(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTNode> SubnodeClass)
{
	using namespace UE::BehaviorTreeEditing::Private;
	FBehaviorTreeAttachCheck Result;
	UBehaviorTreeGraph* Graph = GetOwningGraph(Owner, TEXT("Owner"));
	if (!Graph)
	{
		return Result;
	}
	if (!*SubnodeClass || !(SubnodeClass->IsChildOf(UBTDecorator::StaticClass()) || SubnodeClass->IsChildOf(UBTService::StaticClass())))
	{
		Raise(FString::Printf(TEXT("%s is not a decorator or service class."), *GetNameSafe(*SubnodeClass)));
		return Result;
	}
	const ESubnodeKind Kind = SubnodeClass->IsChildOf(UBTService::StaticClass()) ? ESubnodeKind::Service : ESubnodeKind::Decorator;
	Result.Reason = IsPlaceableNodeClass(SubnodeClass)
		? AttachRefusal(*Owner, Kind, *Graph)
		: FString::Printf(TEXT("%s is not a placeable %s: abstract, deprecated or hidden from the editor's add menu.")
			, *SubnodeClass->GetName(), KindName(Kind));
	Result.bAllowed = Result.Reason.IsEmpty();
	return Result;
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddDecorator(
	UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return AddSubnode(Owner, UBehaviorTreeGraphNode_Decorator::StaticClass(), *DecoratorClass, *UBTDecorator::StaticClass(), Index);
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddService(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTService> ServiceClass, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return AddSubnode(Owner, UBehaviorTreeGraphNode_Service::StaticClass(), *ServiceClass, *UBTService::StaticClass(), Index);
}

void UBehaviorTreeEditingSubsystem::MoveSubnode(UBehaviorTreeGraphNode* Subnode, UBehaviorTreeGraphNode* NewOwner, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraphNode* OldOwner = GetEditableSubnodeOwner(Subnode);
	UBehaviorTreeGraph* Graph = OldOwner ? GetOwningGraph(NewOwner, TEXT("NewOwner")) : nullptr;
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	if (OldOwner->GetOuter() != Graph)
	{
		Raise(FString::Printf(TEXT("%s and %s belong to different graphs; a subnode only moves within its own tree.")
			, *NodeLabel(Subnode), *NodeLabel(NewOwner)));
		return;
	}
	const ESubnodeKind Kind = KindOf(*Subnode);
	const FString Refusal = OldOwner == NewOwner ? FString() : AttachRefusal(*NewOwner, Kind, *Graph);
	if (!Refusal.IsEmpty())
	{
		Raise(Refusal + TEXT(" CanAttachSubnode reports this in advance."));
		return;
	}
	if (!CheckSubnodeHasInstance(Subnode, TEXT("moved")))
	{
		return;
	}
	if (OldOwner == NewOwner)
	{
		const TArray<TObjectPtr<UBehaviorTreeGraphNode>>& Bucket = BucketFor(*NewOwner, Kind);
		if (ReorderTarget(*Subnode, Bucket, Index) == Bucket.IndexOfByKey(Subnode))
		{
			return;
		}
	}
	const FScopedTransaction Transaction(LOCTEXT("MoveSubnode", "Move Behavior Tree Subnode"));
	Graph->Modify();
	OldOwner->Modify();
	NewOwner->Modify();
	Subnode->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	if (OldOwner != NewOwner)
	{
		// detach from the old owner, re-parent, attach to the new one, then the node settles at Index
		OldOwner->RemoveSubNode(Subnode);
		Subnode->ParentNode = NewOwner;
		NewOwner->SubNodes.Add(Subnode);
		NewOwner->OnSubNodeAdded(Subnode);
	}
	ReorderSubnode(*NewOwner, *Subnode, BucketFor(*NewOwner, Kind), Index);
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

void UBehaviorTreeEditingSubsystem::RemoveSubnode(UBehaviorTreeGraphNode* Subnode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraphNode* Owner = GetEditableSubnodeOwner(Subnode);
	UBehaviorTreeGraph* Graph = Owner ? Cast<UBehaviorTreeGraph>(Owner->GetOuter()) : nullptr;
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveSubnode", "Remove Behavior Tree Subnode"));
	Graph->Modify();
	Owner->Modify();
	Subnode->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	Owner->RemoveSubNode(Subnode);
	Subnode->DestroyNode();
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

namespace UE::BehaviorTreeEditing::Private
{
	// A transient graph node of the class Original has, with pins but no instance, so the schema can judge a copy of
	// Original under a pin without the original's links, cycles or occupied slots getting in the way.
	UBehaviorTreeGraphNode* MakePinProbe(const UBehaviorTreeGraphNode& Original)
	{
		UBehaviorTreeGraphNode* Probe = NewObject<UBehaviorTreeGraphNode>(GetTransientPackage(), Original.GetClass(), NAME_None, RF_Transient);
		Probe->AllocateDefaultPins();
		return Probe;
	}

	void PasteWithNoFixup(const TSet<UEdGraphNode*>&, const TMap<FGuid, FGuid>&)
	{
	}

	// Removes pasted nodes again when the copy cannot be completed, so a raise leaves the graph's node list as it was.
	void DiscardPasted(const TSet<UEdGraphNode*>& Pasted)
	{
		for (UEdGraphNode* EdNode : Pasted)
		{
			if (EdNode)
			{
				EdNode->DestroyNode();
			}
		}
	}
} // namespace UE::BehaviorTreeEditing::Private

// ------------------------------------------------------------------ //
// Copy
// ------------------------------------------------------------------ //

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeEditingSubsystem::CopyNodes(
	const TArray<UBehaviorTreeGraphNode*>& Nodes, UBehaviorTreeGraphNode* TargetParent, int32 Index, int32 OutputPin)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (Nodes.Num() == 0)
	{
		Raise(TEXT("Nodes is empty."));
		return {};
	}
	UBehaviorTreeGraph* TargetGraph = GetOwningGraph(TargetParent, TEXT("TargetParent"));
	if (!TargetGraph || !CheckWritable(GetTree(*TargetGraph)) || !CheckNotSimulating())
	{
		return {};
	}
	UBehaviorTreeGraph* SourceGraph = GetOwningGraph(Nodes[0], TEXT("Nodes[0]"));
	if (!SourceGraph)
	{
		return {};
	}
	UBehaviorTreeGraphNode* SharedParent = nullptr;
	for (UBehaviorTreeGraphNode* Node : Nodes)
	{
		if (!GetOwningGraph(Node, TEXT("Nodes[]")))
		{
			return {};
		}
		if (Node->GetOuter() != SourceGraph)
		{
			Raise(TEXT("Nodes belong to different graphs; copy from one tree at a time."));
			return {};
		}
		if (Node->IsA<UBehaviorTreeGraphNode_Root>())
		{
			Raise(TEXT("The root node cannot be copied."));
			return {};
		}
		if (IsSubnode(*Node))
		{
			Raise(FString::Printf(TEXT("%s is a decorator or service, not a composite or task; use CopySubnode."), *NodeLabel(Node)));
			return {};
		}
		if (Nodes.FilterByPredicate([Node](const UBehaviorTreeGraphNode* Other) { return Other == Node; }).Num() > 1)
		{
			Raise(FString::Printf(TEXT("%s is listed twice."), *NodeLabel(Node)));
			return {};
		}
		UBehaviorTreeGraphNode* Parent = nullptr;
		FindParentPin(*Node, Parent);
		if (Node != Nodes[0] && Parent != SharedParent)
		{
			Raise(TEXT("Nodes must share one parent; copy each branch separately."));
			return {};
		}
		SharedParent = Parent;
	}
	UEdGraphPin* TargetOut = GetOutputPin(*TargetParent, OutputPin);
	if (!TargetOut)
	{
		return {};
	}
	if (IsSingleLinkPin(*TargetOut) && (Nodes.Num() > 1 || TargetOut->LinkedTo.Num() > 0))
	{
		Raise(FString::Printf(TEXT("Output pin '%s' of %s takes one link%s."), *TargetOut->PinName.ToString(), *NodeLabel(TargetParent)
			, TargetOut->LinkedTo.Num() > 0 ? TEXT(" and already holds it; remove or reparent it first") : TEXT("; copy one node")));
		return {};
	}
	for (UBehaviorTreeGraphNode* Node : Nodes)
	{
		UBehaviorTreeGraphNode* Probe = MakePinProbe(*Node);
		UEdGraphPin* ProbeIn = GetInputPin(*Probe);
		const FPinConnectionResponse Response = ProbeIn ? TargetGraph->GetSchema()->CanCreateConnection(TargetOut, ProbeIn)
			: FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, TEXT("the node has no input pin"));
		Probe->MarkAsGarbage();
		if (Response.Response == CONNECT_RESPONSE_DISALLOW)
		{
			Raise(FString::Printf(TEXT("Cannot link a copy of %s under %s: %s. CanConnectNodes reports this in advance.")
				, *NodeLabel(Node), *NodeLabel(TargetParent), *Response.Message.ToString()));
			return {};
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("CopyNodes", "Copy Behavior Tree Nodes"));
	TargetGraph->Modify();
	TargetParent->Modify();
	if (UBehaviorTree* Tree = GetTree(*TargetGraph))
	{
		Tree->Modify();
	}

	TArray<UEdGraphNode*> Roots(Nodes);
	const FString Text = UE::AIGraph::ExportNodesToText(Roots, /*bWithDescendants*/true);
	TMap<FGuid, FGuid> NewToOldGuid;
	const FVector2D Location(TargetParent->NodePosX, TargetParent->NodePosY + 2 * ChildYSpacing);
	const TSet<UEdGraphNode*> Pasted = UE::AIGraph::PasteNodesFromText(TargetGraph, Text, Location, nullptr
		, [&NewToOldGuid](const TSet<UEdGraphNode*>&, const TMap<FGuid, FGuid>& Mapping) { NewToOldGuid = Mapping; });

	// each input's copy is the pasted node whose old guid was the input's; descendants keep their links among themselves
	TArray<UBehaviorTreeGraphNode*> Copies;
	for (UBehaviorTreeGraphNode* Node : Nodes)
	{
		UBehaviorTreeGraphNode* Copy = nullptr;
		for (UEdGraphNode* EdNode : Pasted)
		{
			if (EdNode && NewToOldGuid.FindRef(EdNode->NodeGuid) == Node->NodeGuid)
			{
				Copy = Cast<UBehaviorTreeGraphNode>(EdNode);
				break;
			}
		}
		if (!Copy)
		{
			DiscardPasted(Pasted);
			Raise(FString::Printf(TEXT("The paste produced no copy of %s; nothing was linked."), *NodeLabel(Node)));
			return {};
		}
		Copies.Add(Copy);
	}

	TArray<UBehaviorTreeGraphNode*> Siblings = GetLinkedChildren(*TargetOut);
	for (UBehaviorTreeGraphNode* Sibling : Siblings)
	{
		Sibling->Modify();
	}
	int32 Slot = Index < 0 || Index > Siblings.Num() ? Siblings.Num() : Index;
	TArray<FIntPoint> PastedPositions;
	for (UBehaviorTreeGraphNode* Copy : Copies)
	{
		Copy->Modify();
		PastedPositions.Emplace(Copy->NodePosX, Copy->NodePosY);
		Siblings.Insert(Copy, Slot);
		++Slot;
	}
	AssignChildOrder(Siblings, Siblings[0]->NodePosX);
	for (int32 CopyIndex = 0; CopyIndex < Copies.Num(); ++CopyIndex)
	{
		UBehaviorTreeGraphNode* Copy = Copies[CopyIndex];
		Copy->NodePosY = TargetParent->NodePosY + ChildYSpacing;
		// the branch below the copy keeps its pasted layout relative to the copy
		const FIntPoint Delta(Copy->NodePosX - PastedPositions[CopyIndex].X, Copy->NodePosY - PastedPositions[CopyIndex].Y);
		TArray<UBehaviorTreeGraphNode*> Branch;
		CollectBranch(*Copy, Branch);
		for (UBehaviorTreeGraphNode* Descendant : Branch)
		{
			if (Descendant != Copy)
			{
				Descendant->Modify();
				Descendant->NodePosX += Delta.X;
				Descendant->NodePosY += Delta.Y;
			}
		}
		const bool bLinked = TargetGraph->GetSchema()->TryCreateConnection(TargetOut, GetInputPin(*Copy));
		ensureMsgf(bLinked, TEXT("The schema refused to link %s under %s, a link the probe pin's pre-check allowed.")
			, *NodeLabel(Copy), *NodeLabel(TargetParent));
	}
	TargetGraph->RebuildChildOrder(TargetParent);
	FinishEdit(*TargetGraph, UBehaviorTreeGraph::ClearDebuggerFlags);
	return Copies;
}

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::CopySubnode(UBehaviorTreeGraphNode* Subnode, UBehaviorTreeGraphNode* TargetOwner, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraphNode* SourceOwner = GetEditableSubnodeOwner(Subnode);
	UBehaviorTreeGraph* TargetGraph = SourceOwner ? GetOwningGraph(TargetOwner, TEXT("TargetOwner")) : nullptr;
	if (!TargetGraph || !CheckWritable(GetTree(*TargetGraph)) || !CheckNotSimulating())
	{
		return nullptr;
	}
	const ESubnodeKind Kind = KindOf(*Subnode);
	if (!CheckSubnodeHasInstance(Subnode, TEXT("copied")))
	{
		return nullptr;
	}
	const FString Refusal = AttachRefusal(*TargetOwner, Kind, *TargetGraph);
	if (!Refusal.IsEmpty())
	{
		Raise(Refusal + TEXT(" CanAttachSubnode reports this in advance."));
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("CopySubnode", "Copy Behavior Tree Subnode"));
	TargetGraph->Modify();
	TargetOwner->Modify();
	if (UBehaviorTree* Tree = GetTree(*TargetGraph))
	{
		Tree->Modify();
	}
	const FString Text = UE::AIGraph::ExportNodesToText(TArray<UEdGraphNode*>({ Subnode }), /*bWithDescendants*/false);
	const TSet<UEdGraphNode*> Pasted = UE::AIGraph::PasteNodesFromText(TargetGraph, Text, FVector2D::ZeroVector, TargetOwner, &PasteWithNoFixup);

	UBehaviorTreeGraphNode* Copy = nullptr;
	for (UEdGraphNode* EdNode : Pasted)
	{
		if (UBehaviorTreeGraphNode* Candidate = Cast<UBehaviorTreeGraphNode>(EdNode))
		{
			if (Candidate->ParentNode == TargetOwner)
			{
				Copy = Candidate;
				break;
			}
		}
	}
	if (!Copy)
	{
		DiscardPasted(Pasted);
		Raise(FString::Printf(TEXT("%s could not be copied onto %s."), *NodeLabel(Subnode), *NodeLabel(TargetOwner)));
		return nullptr;
	}
	ReorderSubnode(*TargetOwner, *Copy, BucketFor(*TargetOwner, Kind), Index);
	FinishEdit(*TargetGraph, UBehaviorTreeGraph::ClearDebuggerFlags);
	return Copy;
}

// ------------------------------------------------------------------ //
// Composite decorators
// ------------------------------------------------------------------ //

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddCompositeDecorator(UBehaviorTreeGraphNode* Owner, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	return AttachNewSubnode(Owner, UBehaviorTreeGraphNode_CompositeDecorator::StaticClass(), nullptr, Index);
}

UBehaviorTreeDecoratorGraphNode* UBehaviorTreeEditingSubsystem::AddCompositeDecoratorCondition(
	UBehaviorTreeGraphNode* CompositeDecorator, TSubclassOf<UBTDecorator> DecoratorClass)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetCompositeDecorator(CompositeDecorator, LogicGraph);
	if (!Composite || !CheckWritable(GetTree(*CastChecked<UBehaviorTreeGraph>(Composite->GetOuter()))) || !CheckNotSimulating()
		|| !CheckEditableComposite(*Composite) || !CheckPlaceable(*DecoratorClass, *UBTDecorator::StaticClass()))
	{
		return nullptr;
	}
	UBehaviorTreeDecoratorGraphNode_Decorator* Condition = nullptr;
	EditLogicGraph(*Composite, *LogicGraph, LOCTEXT("AddCondition", "Add Composite Decorator Condition"), [&Condition, LogicGraph, DecoratorClass]()
	{
		Condition = NewObject<UBehaviorTreeDecoratorGraphNode_Decorator>(LogicGraph, NAME_None, RF_Transactional);
		Condition->ClassData = FGraphNodeClassData(*DecoratorClass, FString());
		SpawnLogicGraphNode(*LogicGraph, Condition);
	});
	return Condition;
}

UBehaviorTreeDecoratorGraphNode* UBehaviorTreeEditingSubsystem::AddCompositeDecoratorOperation(
	UBehaviorTreeGraphNode* CompositeDecorator, EBehaviorTreeDecoratorLogicOperation Operation)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetCompositeDecorator(CompositeDecorator, LogicGraph);
	if (!Composite || !CheckWritable(GetTree(*CastChecked<UBehaviorTreeGraph>(Composite->GetOuter()))) || !CheckNotSimulating()
		|| !CheckEditableComposite(*Composite))
	{
		return nullptr;
	}
	EDecoratorLogicMode::Type Mode = EDecoratorLogicMode::Sink;
	switch (Operation)
	{
	case EBehaviorTreeDecoratorLogicOperation::And:
		Mode = EDecoratorLogicMode::And;
		break;
	case EBehaviorTreeDecoratorLogicOperation::Or:
		Mode = EDecoratorLogicMode::Or;
		break;
	case EBehaviorTreeDecoratorLogicOperation::Not:
		Mode = EDecoratorLogicMode::Not;
		break;
	default:
		break;
	}
	if (Mode == EDecoratorLogicMode::Sink)
	{
		Raise(TEXT("Operation must be And, Or or Not; conditions are added with AddCompositeDecoratorCondition."));
		return nullptr;
	}
	UBehaviorTreeDecoratorGraphNode_Logic* Logic = nullptr;
	EditLogicGraph(*Composite, *LogicGraph, LOCTEXT("AddOperation", "Add Composite Decorator Operation"), [&Logic, LogicGraph, Mode]()
	{
		Logic = NewObject<UBehaviorTreeDecoratorGraphNode_Logic>(LogicGraph, NAME_None, RF_Transactional);
		// pins depend on the mode, so it is set before AllocateDefaultPins
		Logic->LogicMode = Mode;
		SpawnLogicGraphNode(*LogicGraph, Logic);
	});
	return Logic;
}

UBTDecorator* UBehaviorTreeEditingSubsystem::GetCompositeDecoratorCondition(UBehaviorTreeDecoratorGraphNode* ConditionNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	if (!GetLogicGraphOwner(ConditionNode, LogicGraph, TEXT("ConditionNode")))
	{
		return nullptr;
	}
	const UBehaviorTreeDecoratorGraphNode_Decorator* Condition = Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(ConditionNode);
	if (!Condition)
	{
		Raise(FString::Printf(TEXT("%s is not a condition node; operations and the output node test no decorator."), *ConditionNode->GetName()));
		return nullptr;
	}
	return Cast<UBTDecorator>(Condition->NodeInstance);
}

void UBehaviorTreeEditingSubsystem::ConnectCompositeDecoratorNodes(
	UBehaviorTreeDecoratorGraphNode* From, UBehaviorTreeDecoratorGraphNode* To, int32 InputIndex)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* FromGraph = nullptr;
	UBehaviorTreeDecoratorGraph* ToGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetLogicGraphOwner(From, FromGraph, TEXT("From"));
	if (!Composite || !GetLogicGraphOwner(To, ToGraph, TEXT("To")))
	{
		return;
	}
	if (FromGraph != ToGraph)
	{
		Raise(TEXT("From and To belong to different composite decorators."));
		return;
	}
	if (!CheckWritable(GetTree(*CastChecked<UBehaviorTreeGraph>(Composite->GetOuter()))) || !CheckNotSimulating()
		|| !CheckEditableComposite(*Composite))
	{
		return;
	}
	UEdGraphPin* FromOut = From->GetOutputPin();
	if (!FromOut)
	{
		Raise(FString::Printf(TEXT("%s has no output; the output node only receives links."), *From->GetName()));
		return;
	}
	if (FromOut->LinkedTo.Num() > 0)
	{
		Raise(FString::Printf(TEXT("%s already feeds %s; a node has one output link.")
			, *From->GetName(), *FromOut->LinkedTo[0]->GetOwningNode()->GetName()));
		return;
	}
	UBehaviorTreeDecoratorGraphNode_Logic* ToLogic = Cast<UBehaviorTreeDecoratorGraphNode_Logic>(To);
	if (!ToLogic)
	{
		Raise(FString::Printf(TEXT("%s is a condition and takes no inputs; wire into an operation or the output node."), *To->GetName()));
		return;
	}
	UEdGraphPin* ToIn = nullptr;
	bool bAddPin = false;
	if (InputIndex >= 0)
	{
		ToIn = To->GetInputPin(InputIndex);
		if (!ToIn)
		{
			Raise(FString::Printf(TEXT("%s has no input %d."), *To->GetName(), InputIndex));
			return;
		}
		if (ToIn->LinkedTo.Num() > 0)
		{
			Raise(FString::Printf(TEXT("Input %d of %s is already linked to %s.")
				, InputIndex, *To->GetName(), *ToIn->LinkedTo[0]->GetOwningNode()->GetName()));
			return;
		}
	}
	else
	{
		for (UEdGraphPin* Pin : To->Pins)
		{
			if (Pin && Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0)
			{
				ToIn = Pin;
				break;
			}
		}
		bAddPin = ToIn == nullptr;
		if (bAddPin && !ToLogic->CanAddPins())
		{
			Raise(FString::Printf(TEXT("Every input of %s is linked and only And and Or grow inputs."), *To->GetName()));
			return;
		}
	}
	if (ToIn)
	{
		const FPinConnectionResponse Response = FromGraph->GetSchema()->CanCreateConnection(FromOut, ToIn);
		if (Response.Response == CONNECT_RESPONSE_DISALLOW)
		{
			Raise(FString::Printf(TEXT("Cannot connect %s to %s: %s"), *From->GetName(), *To->GetName()
				, Response.Message.IsEmpty() ? TEXT("the logic graph's schema refuses the link.") : *Response.Message.ToString()));
			return;
		}
	}
	else if (From == To)
	{
		// the schema refuses every linked pin, so a pin still to be added is checked by hand for the one rule left: same node
		Raise(FString::Printf(TEXT("Cannot connect %s to itself."), *From->GetName()));
		return;
	}
	EditLogicGraph(*Composite, *FromGraph, LOCTEXT("ConnectLogic", "Connect Composite Decorator Nodes")
		, [From, To, FromOut, ToIn, ToLogic, bAddPin]()
	{
		From->Modify();
		To->Modify();
		UEdGraphPin* Target = bAddPin ? ToLogic->AddInputPin() : ToIn;
		const bool bLinked = To->GetSchema()->TryCreateConnection(FromOut, Target);
		ensureMsgf(bLinked, TEXT("The logic graph's schema refused to link %s to %s, a link the pre-checks allowed.")
			, *From->GetName(), *To->GetName());
	});
}

void UBehaviorTreeEditingSubsystem::DisconnectCompositeDecoratorNodes(UBehaviorTreeDecoratorGraphNode* From, UBehaviorTreeDecoratorGraphNode* To)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* FromGraph = nullptr;
	UBehaviorTreeDecoratorGraph* ToGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetLogicGraphOwner(From, FromGraph, TEXT("From"));
	if (!Composite || !GetLogicGraphOwner(To, ToGraph, TEXT("To")))
	{
		return;
	}
	if (FromGraph != ToGraph)
	{
		Raise(TEXT("From and To belong to different composite decorators."));
		return;
	}
	if (!CheckWritable(GetTree(*CastChecked<UBehaviorTreeGraph>(Composite->GetOuter()))) || !CheckNotSimulating()
		|| !CheckEditableComposite(*Composite))
	{
		return;
	}
	UEdGraphPin* FromOut = From->GetOutputPin();
	UEdGraphPin* ToIn = nullptr;
	for (UEdGraphPin* Pin : To->Pins)
	{
		if (Pin && Pin->Direction == EGPD_Input && FromOut && Pin->LinkedTo.Contains(FromOut))
		{
			ToIn = Pin;
			break;
		}
	}
	if (!ToIn)
	{
		Raise(FString::Printf(TEXT("%s does not feed %s."), *From->GetName(), *To->GetName()));
		return;
	}
	EditLogicGraph(*Composite, *FromGraph, LOCTEXT("DisconnectLogic", "Disconnect Composite Decorator Nodes"), [From, To, FromOut, ToIn]()
	{
		From->Modify();
		To->Modify();
		FromOut->BreakLinkTo(ToIn);
	});
}

void UBehaviorTreeEditingSubsystem::RemoveCompositeDecoratorNode(UBehaviorTreeDecoratorGraphNode* Node)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetLogicGraphOwner(Node, LogicGraph, TEXT("Node"));
	if (!Composite || !CheckWritable(GetTree(*CastChecked<UBehaviorTreeGraph>(Composite->GetOuter()))) || !CheckNotSimulating()
		|| !CheckEditableComposite(*Composite))
	{
		return;
	}
	const UBehaviorTreeDecoratorGraphNode_Logic* Logic = Cast<UBehaviorTreeDecoratorGraphNode_Logic>(Node);
	if (Logic && Logic->LogicMode == EDecoratorLogicMode::Sink)
	{
		Raise(TEXT("The output node of a composite decorator cannot be removed; remove the composite decorator with RemoveSubnode."));
		return;
	}
	EditLogicGraph(*Composite, *LogicGraph, LOCTEXT("RemoveLogicNode", "Remove Composite Decorator Node"), [Node]()
	{
		Node->Modify();
		Node->DestroyNode();
	});
}

TArray<UBehaviorTreeDecoratorGraphNode*> UBehaviorTreeEditingSubsystem::GetCompositeDecoratorGraphNodes(UBehaviorTreeGraphNode* CompositeDecorator)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	if (!GetCompositeDecorator(CompositeDecorator, LogicGraph))
	{
		return {};
	}
	TArray<UBehaviorTreeDecoratorGraphNode*> Result;
	if (UBehaviorTreeDecoratorGraphNode* Output = FindOutputNode(*LogicGraph))
	{
		Result.Add(Output);
	}
	for (UEdGraphNode* Node : LogicGraph->Nodes)
	{
		UBehaviorTreeDecoratorGraphNode* Inner = Cast<UBehaviorTreeDecoratorGraphNode>(Node);
		if (Inner && !Result.Contains(Inner))
		{
			Result.Add(Inner);
		}
	}
	return Result;
}

FBehaviorTreeCompositeDecoratorLogic UBehaviorTreeEditingSubsystem::GetCompositeDecoratorLogic(UBehaviorTreeGraphNode* CompositeDecorator)
{
	using namespace UE::BehaviorTreeEditing::Private;
	FBehaviorTreeCompositeDecoratorLogic Result;
	UBehaviorTreeDecoratorGraph* LogicGraph = nullptr;
	UBehaviorTreeGraphNode_CompositeDecorator* Composite = GetCompositeDecorator(CompositeDecorator, LogicGraph);
	if (!Composite)
	{
		return Result;
	}
	TArray<UBTDecorator*> Decorators;
	TArray<FBTDecoratorLogic> Operations;
	Composite->CollectDecoratorData(Decorators, Operations);
	Result.Decorators.Append(Decorators);
	Result.Operations.Reserve(Operations.Num());
	for (const FBTDecoratorLogic& Operation : Operations)
	{
		FBehaviorTreeDecoratorLogicEntry& Entry = Result.Operations.AddDefaulted_GetRef();
		Entry.Operation = static_cast<EBehaviorTreeDecoratorLogicOperation>(Operation.Operation.GetValue());
		Entry.Number = Operation.Number;
	}
	Result.Description = Composite->GetDescription().ToString();
	return Result;
}

// ------------------------------------------------------------------ //
// Abort modes
// ------------------------------------------------------------------ //

TArray<TEnumAsByte<EBTFlowAbortMode::Type>> UBehaviorTreeEditingSubsystem::GetValidFlowAbortModes(UBTDecorator* Decorator)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!Decorator)
	{
		Raise(TEXT("Decorator is null."));
		return {};
	}
	return Decorator->GetValidFlowAbortModes();
}

void UBehaviorTreeEditingSubsystem::SetFlowAbortMode(UBTDecorator* Decorator, TEnumAsByte<EBTFlowAbortMode::Type> Mode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!Decorator)
	{
		Raise(TEXT("Decorator is null."));
		return;
	}
	UBehaviorTreeGraphNode* GraphNode = GetGraphNode(Decorator);
	UBehaviorTreeGraph* Graph = GraphNode ? Cast<UBehaviorTreeGraph>(GraphNode->GetOuter()) : nullptr;
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	if (GraphNode->bInjectedNode)
	{
		Raise(FString::Printf(TEXT("%s is injected from a subtree; edit it in that subtree."), *NodeLabel(GraphNode)));
		return;
	}
	const TArray<TEnumAsByte<EBTFlowAbortMode::Type>> ValidModes = Decorator->GetValidFlowAbortModes();
	if (!ValidModes.Contains(Mode))
	{
		// enum entry names rather than the panel's display strings, so a script caller can map them back to the enum members
		const UEnum* ModeEnum = StaticEnum<EBTFlowAbortMode::Type>();
		TArray<FString> Names;
		for (const TEnumAsByte<EBTFlowAbortMode::Type> Valid : ValidModes)
		{
			Names.Add(ModeEnum->GetNameStringByValue(Valid.GetValue()));
		}
		const FString ModeNames = Names.IsEmpty() ? FString(TEXT("none")) : FString::Join(Names, TEXT(", "));
		Raise(FString::Printf(TEXT("%s cannot use abort mode %s here; valid modes: %s.")
			, *Decorator->GetNodeName(), *ModeEnum->GetNameStringByValue(Mode.GetValue()), *ModeNames));
		return;
	}
	FByteProperty* Property = CastFieldChecked<FByteProperty>(
		UBTDecorator::StaticClass()->FindPropertyByName(TEXT("FlowAbortMode")));
	if (Decorator->GetFlowAbortMode() == Mode)
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("SetFlowAbortMode", "Set Decorator Abort Mode"));
	Graph->Modify();
	GraphNode->Modify();
	Decorator->Modify();
	UBehaviorTree* Tree = GetTree(*Graph);
	if (Tree)
	{
		Tree->Modify();
	}
	Decorator->PreEditChange(Property);
	Property->SetPropertyValue_InContainer(Decorator, static_cast<uint8>(Mode.GetValue()));
	FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
	Decorator->PostEditChangeProperty(ChangedEvent);
	if (UBehaviorTreeGraphNode_CompositeDecorator* Composite = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(GraphNode))
	{
		Composite->OnInnerGraphChanged();
	}
	// the compiled tree aliases the decorator instance, so no recompile; the bump lets parent trees refresh their injected copies
	Graph->ModCounter++;
	Graph->NotifyGraphChanged();
	if (Tree)
	{
		Tree->PostEditChange();
		Tree->MarkPackageDirty();
	}
}

// ------------------------------------------------------------------ //
// Root decorators
// ------------------------------------------------------------------ //

UBehaviorTreeGraphNode* UBehaviorTreeEditingSubsystem::AddRootDecorator(
	UBehaviorTree* BehaviorTree, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (BehaviorTree && !CheckWritable(BehaviorTree))
	{
		return nullptr;
	}
	UBehaviorTreeGraphNode* RootComposite = FindRootCompositeForWrite(BehaviorTree);
	if (!RootComposite)
	{
		return nullptr;
	}
	return AddSubnode(RootComposite, UBehaviorTreeGraphNode_Decorator::StaticClass(), *DecoratorClass, *UBTDecorator::StaticClass(), Index);
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeEditingSubsystem::GetRootDecoratorGraphNodes(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = FindGraph(BehaviorTree);
	if (!Graph)
	{
		return {};
	}
	const UBehaviorTreeGraphNode* RootComposite = FindRootComposite(*Graph);
	if (!RootComposite)
	{
		RaiseNoRootComposite(*BehaviorTree);
		return {};
	}
	return ToRawArray(RootComposite->Decorators);
}

// ------------------------------------------------------------------ //
// Subtrees
// ------------------------------------------------------------------ //

namespace UE::BehaviorTreeEditing::Private
{
	// UpdateInjectedNodes may rewrite any Run Behavior node's injected decorators, so each one goes into the transaction.
	void ModifySubtreeTaskNodes(UBehaviorTreeGraph& Graph)
	{
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node && Node->IsA<UBehaviorTreeGraphNode_SubtreeTask>())
			{
				Node->Modify();
			}
		}
	}

	// The staleness test of UBehaviorTreeGraphNode_SubtreeTask::UpdateInjectedNodes, read without running it, so a
	// refresh that would change nothing opens no transaction and dirties nothing: the injected nodes are keyed on the
	// subtree's name and its graph's ModCounter, empty and zero without a subtree.
	bool HasStaleInjectedNodes(const UBehaviorTreeGraphNode_SubtreeTask& SubtreeNode)
	{
		const UBTTask_RunBehavior* MyNode = Cast<UBTTask_RunBehavior>(SubtreeNode.NodeInstance);
		if (!MyNode)
		{
			return false;
		}
		const UBehaviorTree* Subtree = MyNode->GetSubtreeAsset();
		const UBehaviorTreeGraph* SubtreeGraph = Subtree ? Cast<UBehaviorTreeGraph>(Subtree->BTGraph) : nullptr;
		const FString Path = Subtree ? Subtree->GetName() : FString();
		const int32 Version = SubtreeGraph ? SubtreeGraph->ModCounter : 0;
		return Path != SubtreeNode.SubtreePath || Version != SubtreeNode.SubtreeVersion;
	}

	bool HasStaleInjectedNodes(const UBehaviorTreeGraph& Graph)
	{
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			const UBehaviorTreeGraphNode_SubtreeTask* SubtreeNode = Cast<UBehaviorTreeGraphNode_SubtreeTask>(Node);
			if (SubtreeNode && HasStaleInjectedNodes(*SubtreeNode))
			{
				return true;
			}
		}
		return false;
	}
} // namespace UE::BehaviorTreeEditing::Private

void UBehaviorTreeEditingSubsystem::SetSubtree(UBehaviorTreeGraphNode* RunBehaviorNode, UBehaviorTree* Subtree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetOwningGraph(RunBehaviorNode, TEXT("RunBehaviorNode"));
	if (!Graph || !CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	UBTTask_RunBehavior* Run = Cast<UBTTask_RunBehavior>(RunBehaviorNode->NodeInstance);
	if (!Run)
	{
		Raise(FString::Printf(TEXT("%s is not a Run Behavior task."), *NodeLabel(RunBehaviorNode)));
		return;
	}
	if (Run->GetSubtreeAsset() == Subtree)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetSubtree", "Set Behavior Tree Subtree"));
	Graph->Modify();
	ModifySubtreeTaskNodes(*Graph);
	RunBehaviorNode->Modify();
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	// the property-change notifications a details-panel edit makes; BehaviorAsset is protected, so through the property
	FObjectProperty* AssetProperty = CastFieldChecked<FObjectProperty>(UBTTask_RunBehavior::StaticClass()->FindPropertyByName(TEXT("BehaviorAsset")));
	Run->Modify();
	Run->PreEditChange(AssetProperty);
	AssetProperty->SetObjectPropertyValue_InContainer(Run, Subtree);
	FPropertyChangedEvent ChangedEvent(AssetProperty, EPropertyChangeType::ValueSet);
	Run->PostEditChangeProperty(ChangedEvent);
	if (UBehaviorTreeGraphNode_SubtreeTask* SubtreeNode = Cast<UBehaviorTreeGraphNode_SubtreeTask>(RunBehaviorNode))
	{
		// the refresh cache keys on the subtree's short name and ModCounter, so a swap between same-named assets would be missed
		SubtreeNode->SubtreePath.Empty();
	}
	// mirrors FBehaviorTreeEditor::OnFinishedChangingProperties for BehaviorAsset
	Graph->UpdateInjectedNodes();
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

void UBehaviorTreeEditingSubsystem::RefreshInjectedNodes(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!BehaviorTree)
	{
		Raise(TEXT("BehaviorTree is null."));
		return;
	}
	if (!CheckWritable(BehaviorTree) || !CheckNotSimulating())
	{
		return;
	}
	// no graph, nothing injected: a no-op, whether or not the tree carries a compiled root
	UBehaviorTreeGraph* Graph = BehaviorTree->BTGraph ? FindGraphOrNull(BehaviorTree) : nullptr;
	if (!Graph || !HasStaleInjectedNodes(*Graph))
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("RefreshInjectedNodes", "Refresh Injected Behavior Tree Nodes"));
	Graph->Modify();
	ModifySubtreeTaskNodes(*Graph);
	BehaviorTree->Modify();
	// mirrors FBehaviorTreeEditor::OnPackageSaved
	Graph->UpdateInjectedNodes();
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

UBehaviorTree* UBehaviorTreeEditingSubsystem::GetInjectingSubtree(UBehaviorTreeGraphNode* InjectedNode)
{
	using namespace UE::BehaviorTreeEditing::Private;
	const UBehaviorTreeGraph* Graph = GetOwningGraph(InjectedNode, TEXT("InjectedNode"));
	if (!Graph)
	{
		return nullptr;
	}
	if (!InjectedNode->bInjectedNode)
	{
		Raise(FString::Printf(TEXT("%s is not injected from a subtree; it belongs to this tree."), *NodeLabel(InjectedNode)));
		return nullptr;
	}
	const UBehaviorTreeGraphNode* Owner = FindSubnodeOwner(*Graph, *InjectedNode);
	const UBTTask_RunBehavior* Run = Owner ? Cast<UBTTask_RunBehavior>(Owner->NodeInstance) : nullptr;
	if (!Run)
	{
		Raise(FString::Printf(TEXT("%s is marked injected but does not hang under a Run Behavior task."), *NodeLabel(InjectedNode)));
		return nullptr;
	}
	return Run->GetSubtreeAsset();
}

namespace UE::BehaviorTreeEditing::Private
{
	// Behavior Tree nodes record no size; the measure AutoArrange uses knows about decorators and services and open editors.
	FIntRect BehaviorTreeNodeRect(const UEdGraphNode& Node)
	{
		const UBehaviorTreeGraphNode* BTNode = Cast<UBehaviorTreeGraphNode>(&Node);
		if (!BTNode)
		{
			return UE::AIGraph::GetNodeRect(Node);
		}
		const FVector2D Size = UE::BehaviorTreeScripting::MeasureNodeSize(*BTNode);
		return UE::AIGraph::MakeNodeRect(FIntPoint(Node.NodePosX, Node.NodePosY), FMath::CeilToInt32(Size.X), FMath::CeilToInt32(Size.Y));
	}
} // namespace UE::BehaviorTreeEditing::Private

UEdGraphNode_Comment* UBehaviorTreeEditingSubsystem::AddCommentBox(UBehaviorTree* BehaviorTree, const FString& Text
	, const TArray<UEdGraphNode*>& Nodes, int32 Padding)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!CheckWritable(BehaviorTree) || !CheckNotSimulating())
	{
		return nullptr;
	}
	// the nodes to wrap live in the graph, so a tree without one has nothing to wrap
	UBehaviorTreeGraph* Graph = FindGraph(BehaviorTree);
	if (!Graph)
	{
		return nullptr;
	}
	if (!UE::AIGraph::CheckCommentBoxNodes(Graph, Nodes, Padding, &BehaviorTreeNodeRect))
	{
		return nullptr;
	}
	const FScopedTransaction Transaction(LOCTEXT("AddCommentBox", "Add Comment Box"));
	BehaviorTree->Modify();
	UEdGraphNode_Comment* Comment = UE::AIGraph::AddCommentBoxAroundNodes(Graph, Text, Nodes, Padding, &BehaviorTreeNodeRect);
	if (Comment)
	{
		FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
	}
	return Comment;
}

UEdGraphNode_Comment* UBehaviorTreeEditingSubsystem::AddCommentBoxAt(UBehaviorTree* BehaviorTree, const FString& Text, const FBox2D& Rect)
{
	using namespace UE::BehaviorTreeEditing::Private;
	// writability first: GetOrCreateGraph creates the graph of a never-opened tree, which a refusal must not do
	if (!BehaviorTree || !CheckWritable(BehaviorTree) || !CheckNotSimulating())
	{
		if (!BehaviorTree)
		{
			Raise(TEXT("BehaviorTree is null."));
		}
		return nullptr;
	}
	const double Limit = UE::AIGraph::MaxCommentBoxCoordinate;
	if (!FMath::IsFinite(Rect.Min.X) || !FMath::IsFinite(Rect.Min.Y) || !FMath::IsFinite(Rect.Max.X) || !FMath::IsFinite(Rect.Max.Y)
		|| FMath::Abs(Rect.Min.X) > Limit || FMath::Abs(Rect.Min.Y) > Limit || FMath::Abs(Rect.Max.X) > Limit || FMath::Abs(Rect.Max.Y) > Limit)
	{
		Raise(FString::Printf(TEXT("Rect is not finite or exceeds the graph's coordinate range of %d."), UE::AIGraph::MaxCommentBoxCoordinate));
		return nullptr;
	}
	const FIntRect Bounds(FMath::FloorToInt32(Rect.Min.X), FMath::FloorToInt32(Rect.Min.Y)
		, FMath::CeilToInt32(Rect.Max.X), FMath::CeilToInt32(Rect.Max.Y));
	if (!UE::AIGraph::CheckCommentBoxRect(Bounds))
	{
		return nullptr;
	}
	if (!CheckNoUnwrappedRoot(*BehaviorTree))
	{
		return nullptr;
	}
	const FScopedTransaction Transaction(LOCTEXT("AddCommentBoxAt", "Add Comment Box"));
	UBehaviorTreeGraph* Graph = GetOrCreateGraph(BehaviorTree);
	if (!Graph)
	{
		return nullptr;
	}
	BehaviorTree->Modify();
	UEdGraphNode_Comment* Comment = UE::AIGraph::AddCommentBoxAt(Graph, Text, Bounds);
	if (Comment)
	{
		FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
	}
	return Comment;
}

TArray<UEdGraphNode_Comment*> UBehaviorTreeEditingSubsystem::GetCommentBoxes(UBehaviorTree* BehaviorTree)
{
	using namespace UE::BehaviorTreeEditing::Private;
	UBehaviorTreeGraph* Graph = GetGraph(BehaviorTree);
	return Graph ? UE::AIGraph::GetCommentBoxes(Graph) : TArray<UEdGraphNode_Comment*>();
}

TArray<UEdGraphNode*> UBehaviorTreeEditingSubsystem::GetCommentBoxNodes(UEdGraphNode_Comment* CommentBox)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (CommentBox && !Cast<UBehaviorTreeGraph>(CommentBox->GetGraph()))
	{
		Raise(FString::Printf(TEXT("%s is not in a Behavior Tree graph."), *CommentBox->GetName()));
		return {};
	}
	return UE::AIGraph::GetNodesInCommentBox(CommentBox, &BehaviorTreeNodeRect);
}

void UBehaviorTreeEditingSubsystem::RemoveCommentBox(UEdGraphNode_Comment* CommentBox)
{
	using namespace UE::BehaviorTreeEditing::Private;
	if (!CommentBox)
	{
		Raise(TEXT("CommentBox is null."));
		return;
	}
	UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(CommentBox->GetGraph());
	if (!Graph || !Graph->Nodes.Contains(CommentBox))
	{
		Raise(FString::Printf(TEXT("%s is not a comment box of a Behavior Tree graph."), *CommentBox->GetName()));
		return;
	}
	if (!CheckWritable(GetTree(*Graph)) || !CheckNotSimulating())
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveCommentBox", "Remove Comment Box"));
	if (UBehaviorTree* Tree = GetTree(*Graph))
	{
		Tree->Modify();
	}
	UE::AIGraph::RemoveCommentBox(CommentBox);
	FinishEdit(*Graph, UBehaviorTreeGraph::ClearDebuggerFlags);
}

bool UBehaviorTreeEditingSubsystem::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	using namespace UE::BehaviorTreeEditing::Private;
	return Provider->IsRestricted();
}

#undef LOCTEXT_NAMESPACE
