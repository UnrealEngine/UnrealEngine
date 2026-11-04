// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperDefinitionEditorGraph.h"
#include "RigMapperDefinition.h"
#include "RigMapperEditorLog.h"
#include "RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperDefinitionEditorGraphSchema.h"
#include "RigMapperUtils.h"
#include "GraphEditor.h"
#include "SGraphNode.h"
#include "SGraphPanel.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "Algo/StableSort.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigMapperDefinitionEditorGraph)

namespace UE::RigMapper::Graph::Private
{
	static bool IsNameLess(const FString& Left, const FString& Right)
	{
		return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
	}

	static bool IsFeatureNameLess(const FRigMapperFeature& Left, const FRigMapperFeature& Right)
	{
		return IsNameLess(Left.Name, Right.Name);
	}

	static void SortDefinitionArrays(URigMapperDefinition& Definition)
	{
		// Graph traversal order is not definition array order for name-keyed features. Only normalize
		// disposable copies. Inputs stay in array order: the runtime assigns each input its array index,
		// so a different input order is a real difference. Operand and key order also stay unchanged.
		Definition.NullOutputs.Sort(IsNameLess);
		Definition.Features.Multiply.Sort(IsFeatureNameLess);
		Definition.Features.WeightedSums.Sort(IsFeatureNameLess);
		Definition.Features.SDKs.Sort(IsFeatureNameLess);
		Definition.Features.MathOps.Sort(IsFeatureNameLess);
	}
}

static UClass* GetGraphNodeClassForFeatureType(ERigMapperFeatureType InNodeType)
{
	switch (InNodeType)
	{
	case ERigMapperFeatureType::Input:       return URigMapperDefinitionEditorGraphNode_Input::StaticClass();
	case ERigMapperFeatureType::WeightedSum: return URigMapperDefinitionEditorGraphNode_WeightedSum::StaticClass();
	case ERigMapperFeatureType::SDK:         return URigMapperDefinitionEditorGraphNode_SDK::StaticClass();
	case ERigMapperFeatureType::Multiply:    return URigMapperDefinitionEditorGraphNode_Multiply::StaticClass();
	case ERigMapperFeatureType::MathOp:		 return URigMapperDefinitionEditorGraphNode_MathOp::StaticClass();
	case ERigMapperFeatureType::Output:      return URigMapperDefinitionEditorGraphNode_Output::StaticClass();
	case ERigMapperFeatureType::NullOutput:  return URigMapperDefinitionEditorGraphNode_NullOutput::StaticClass();
	default:                                 return URigMapperDefinitionEditorGraphNode::StaticClass();
	}
}

URigMapperDefinitionEditorGraph::URigMapperDefinitionEditorGraph(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	Schema = URigMapperDefinitionEditorGraphSchema::StaticClass();
}

void URigMapperDefinitionEditorGraph::Initialize(URigMapperDefinition* InDefinition)
{
	WeakDefinition = InDefinition;
}

void URigMapperDefinitionEditorGraph::PostEditUndo()
{
	Super::PostEditUndo();
	// These lookup maps are not serialized. Headless edits have no toolkit undo client to repair them.
	RebuildNodeMaps();
	RecomputeDefinitionOutOfSync();
	NotifyGraphChanged();
	OnGraphStructureUpdated.Broadcast();
}

bool URigMapperDefinitionEditorGraph::TryReconcileMatchingDefinition()
{
	if (!WeakDefinition.IsValid() || bIsRebuildingGraph)
	{
		return false;
	}
	// The graph or definition can receive its undo callback before UEdGraphNode::PostEditUndo,
	// which normally resolves these references. Compilation must not read unresolved pin links.
	UEdGraphPin::ResolveAllPinReferences();
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>(
		(UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	ApplyToDefinition(Scratch);
	const uint32 DefinitionHash = WeakDefinition->ComputeContentHash();
	if (Scratch->ComputeContentHash() != DefinitionHash)
	{
		URigMapperDefinition* CanonicalDefinition = NewObject<URigMapperDefinition>(
			(UObject*)GetTransientPackage(), NAME_None, RF_Transient);
		CanonicalDefinition->Inputs = WeakDefinition->Inputs;
		CanonicalDefinition->NullOutputs = WeakDefinition->NullOutputs;
		CanonicalDefinition->Outputs = WeakDefinition->Outputs;
		CanonicalDefinition->Features = WeakDefinition->Features;
		UE::RigMapper::Graph::Private::SortDefinitionArrays(*Scratch);
		UE::RigMapper::Graph::Private::SortDefinitionArrays(*CanonicalDefinition);
		if (Scratch->ComputeContentHash() != CanonicalDefinition->ComputeContentHash())
		{
			return false;
		}
	}
	// A transaction can restore graph and definition together, but not this baseline. Keep the
	// restored nodes and links instead of rebuilding them and damaging a subsequent redo.
	SyncedDefinitionContentHash = DefinitionHash;
	SetDefinitionOutOfSync(false);
	return true;
}

void URigMapperDefinitionEditorGraph::ApplyToDefinition()
{
	ApplyToDefinition(WeakDefinition.Get());
}

void URigMapperDefinitionEditorGraph::ApplyToDefinition(URigMapperDefinition* InTargetDefinition)
{
	if (!InTargetDefinition)
	{
		return;
	}

	// Clear existing Definition data
	InTargetDefinition->Inputs.Empty();
	InTargetDefinition->Features.Multiply.Empty();
	InTargetDefinition->Features.WeightedSums.Empty();
	InTargetDefinition->Features.SDKs.Empty();
	InTargetDefinition->Features.MathOps.Empty();
	InTargetDefinition->Outputs.Empty();
	InTargetDefinition->NullOutputs.Empty();

	// Create definition features from graph nodes. Inputs compile in Nodes order, which ConstructNodes
	// seeds with the definition's input order (see there).
	for (UEdGraphNode* Node : Nodes)
	{
		if (URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node))
		{
			RigMapperNode->ApplyToDefinition(InTargetDefinition);
		}
	}

	// Keep the sync hash in step with what was just written, so reopening the asset editor does not
	// trigger a resync of a graph that already matches. Scratch compiles (preview) must not touch it.
	// Same for the out-of-sync flag: only a write to the asset definition clears it.
	if (InTargetDefinition == WeakDefinition.Get())
	{
		SyncedDefinitionContentHash = InTargetDefinition->ComputeContentHash();
		SetDefinitionOutOfSync(false);
	}
}

void URigMapperDefinitionEditorGraph::NormalizeInputNodeOrder()
{
	if (!WeakDefinition.IsValid() || bDefinitionOutOfSync)
	{
		return;
	}
	const TArray<FString>& DefinitionInputs = WeakDefinition->Inputs;
	TArray<int32> InputSlots;
	TArray<URigMapperDefinitionEditorGraphNode*> InputNodesInGraphOrder;
	for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
	{
		URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Nodes[NodeIndex]);
		if (RigMapperNode && RigMapperNode->GetNodeType() == ERigMapperFeatureType::Input)
		{
			InputSlots.Add(NodeIndex);
			InputNodesInGraphOrder.Add(RigMapperNode);
		}
	}
	const auto GetDefinitionIndex = [&DefinitionInputs](const URigMapperDefinitionEditorGraphNode& Node)
	{
		const int32 Index = DefinitionInputs.IndexOfByPredicate([&Node](const FString& Name)
		{
			return Name.Equals(Node.NodeName, ESearchCase::CaseSensitive);
		});
		return Index == INDEX_NONE ? MAX_int32 : Index;
	};
	TArray<URigMapperDefinitionEditorGraphNode*> InputNodesInDefinitionOrder = InputNodesInGraphOrder;
	Algo::StableSort(InputNodesInDefinitionOrder,
		[&GetDefinitionIndex](const URigMapperDefinitionEditorGraphNode* Left, const URigMapperDefinitionEditorGraphNode* Right)
		{
			return GetDefinitionIndex(*Left) < GetDefinitionIndex(*Right);
		});
	if (InputNodesInDefinitionOrder == InputNodesInGraphOrder)
	{
		return;
	}
	// Order-only fix-up of an in-sync graph: the compiled content now matches the definition it was
	// synced to, so the package is not dirtied and the change is not transacted.
	for (int32 Index = 0; Index < InputSlots.Num(); ++Index)
	{
		Nodes[InputSlots[Index]] = InputNodesInDefinitionOrder[Index];
	}
}

void URigMapperDefinitionEditorGraph::RebuildGraph()
{
	// Construction links pins through the same code paths as user edits; without the guard they would
	// mark the rebuilt graph as holding unapplied changes when it exactly matches the definition.
	// Comments survive the rebuild but the nodes they enclose are recreated elsewhere, so remember each
	// comment's contents by node identity until the next layout can refit it.
	TMap<TWeakObjectPtr<UEdGraphNode_Comment>, TArray<FRebuiltNodeKey>> CommentKeys;
	for (const TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>& CommentContent : CollectCommentContents())
	{
		TArray<FRebuiltNodeKey>& Keys = CommentKeys.Add(CommentContent.Key);
		for (const UEdGraphNode* Node : CommentContent.Value)
		{
			const URigMapperDefinitionEditorGraphNode* RigMapperNode = CastChecked<URigMapperDefinitionEditorGraphNode>(Node);
			Keys.Emplace(RigMapperNode->GetNodeType(), RigMapperNode->NodeName);
		}
	}
	RebuiltCommentContents = MoveTemp(CommentKeys);

	bIsRebuildingGraph = true;
	RemoveDefinitionNodes();
	ConstructNodes();
	bIsRebuildingGraph = false;
	// Fit now as well, in case no layout runs before the graph is shown or read.
	for (const TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>& CommentContent : CollectCommentContents())
	{
		URigMapperDefinitionEditorGraphSchema::FitCommentAroundNodes(CommentContent.Key, CommentContent.Value);
	}
	SetDefinitionOutOfSync(false);
	if (WeakDefinition.IsValid())
	{
		SyncedDefinitionContentHash = WeakDefinition->ComputeContentHash();
	}
	NotifyGraphChanged();
	RequestRefreshLayout(true);
	OnGraphStructureUpdated.Broadcast();
}

void URigMapperDefinitionEditorGraph::MarkDefinitionOutOfSync()
{
	if (bIsRebuildingGraph || bDefinitionOutOfSync)
	{
		return;
	}
	SetDefinitionOutOfSync(true);
}

void URigMapperDefinitionEditorGraph::RecomputeDefinitionOutOfSync()
{
	if (bIsRebuildingGraph || !WeakDefinition.IsValid())
	{
		return;
	}

	if (TryReconcileMatchingDefinition())
	{
		return;
	}

	// A graph-only undo after save no longer matches the applied definition. The sync baseline
	// stays outside transactions so restoring the old dirty flag cannot hide those unapplied edits.
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>(
		(UObject*)GetTransientPackage(),
		URigMapperDefinition::StaticClass(),
		NAME_None,
		RF_Transient);
	ApplyToDefinition(Scratch);
	SetDefinitionOutOfSync(Scratch->ComputeContentHash() != SyncedDefinitionContentHash);
}

void URigMapperDefinitionEditorGraph::SetDefinitionOutOfSync(bool bOutOfSync)
{
	if (bIsRebuildingGraph || bDefinitionOutOfSync == bOutOfSync)
	{
		return;
	}
	bDefinitionOutOfSync = bOutOfSync;
	OnDefinitionDirtyStateChanged.Broadcast();
}

bool URigMapperDefinitionEditorGraph::HasSyncConflictWithDefinition() const
{
	if (!WeakDefinition.IsValid() || !bDefinitionOutOfSync)
	{
		return false;
	}
	// D != S while the graph holds unapplied work: an external mutation happened after the artist
	// started editing. Inspection is allowed to report this without compiling or mutating state.
	return WeakDefinition->ComputeContentHash() != SyncedDefinitionContentHash;
}

void URigMapperDefinitionEditorGraph::SyncGraphFromDefinition()
{
	if (!WeakDefinition.IsValid())
	{
		return;
	}

	// Definition notifications can arrive before this graph's PostEditUndo. A stale baseline does
	// not require a rebuild when the transaction restored both representations to matching content.
	if (WeakDefinition->ComputeContentHash() == SyncedDefinitionContentHash || TryReconcileMatchingDefinition())
	{
		return;
	}
	if (bDefinitionOutOfSync)
	{
		UE_LOGF(LogRigMapperEditor, Warning,
			"RigMapper definition %ls changed outside the graph while the graph has unapplied edits; keeping the graph. Apply or discard the graph before accepting the external change.",
			*WeakDefinition->GetPathName());
		return;
	}
	RebuildGraph();
}

void URigMapperDefinitionEditorGraph::ConstructNodes()
{
	if (!WeakDefinition.IsValid())
	{
		return;
	}
	URigMapperDefinition* Definition = WeakDefinition.Get();

	// The runtime indexes inputs by array position, and ApplyToDefinition emits them in Nodes order.
	// Creating them first, in definition order, ties each index to its node rather than its name, so
	// renaming an input keeps its index; new inputs are appended, and undo restores the Nodes order.
	for (const FString& Input : Definition->Inputs)
	{
		if (!InputNodes.Contains(Input))
		{
			ConstructGraphNode(Input, ERigMapperFeatureType::Input);
		}
	}

	for (const TPair<FString, FString>& Output : Definition->Outputs)
	{
		ConstructGraphNodesRec(Definition, Output.Key, true);
	}

	// Generate nodes not related to any output
	TArray<FString> FeatureNames;
	Definition->Features.GetFeatureNames(FeatureNames);
	for (const FString& Feature : FeatureNames)
	{
		if (!WSNodes.Contains(Feature) 
			&& !SDKNodes.Contains(Feature) 
			&& !MathNodes.Contains(Feature) 
			&& !MultiplyNodes.Contains(Feature))
		{
			ConstructGraphNodesRec(Definition, Feature, false);
		}
	}
	for (const FString& NullOutput : Definition->NullOutputs)
	{
		if (!NullOutputNodes.Contains(NullOutput))
		{
			ConstructGraphNode(NullOutput, ERigMapperFeatureType::NullOutput);
		}
	}
}

TArray<URigMapperDefinitionEditorGraphNode*> URigMapperDefinitionEditorGraph::GetNodesByName(const TArray<FString>& Inputs, const TArray<FString>& Features, const TArray<FString>& Outputs, const TArray<FString>& NullOutputs) const
{
	TArray<URigMapperDefinitionEditorGraphNode*> OutNodes;
	OutNodes.Reserve(Inputs.Num() + Features.Num() + Outputs.Num() + NullOutputs.Num());

	auto AddNodesByNameFromMap = [&OutNodes](const TArray<FString>& InArray, TMap<FString, URigMapperDefinitionEditorGraphNode*> InMap)
	{
		for (const FString& NodeName : InArray)
		{
			if (URigMapperDefinitionEditorGraphNode** Node = InMap.Find(NodeName))
			{
				OutNodes.Add(*Node);
			}
		}
	};

	AddNodesByNameFromMap(Inputs, InputNodes);
	AddNodesByNameFromMap(Features, SDKNodes);
	AddNodesByNameFromMap(Features, WSNodes);
	AddNodesByNameFromMap(Features, MultiplyNodes);
	AddNodesByNameFromMap(Features, MathNodes);
	AddNodesByNameFromMap(Outputs, OutputNodes);
	AddNodesByNameFromMap(NullOutputs, NullOutputNodes);

	return OutNodes;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::FindFeatureNodeByName(const FString& InNodeName)
{
	if (URigMapperDefinitionEditorGraphNode* FoundNode = WSNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = SDKNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = MultiplyNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = MathNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = InputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	return nullptr;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::FindOutputNodeByName(const FString& InNodeName)
{
	if (URigMapperDefinitionEditorGraphNode* FoundNode = OutputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	if (URigMapperDefinitionEditorGraphNode* FoundNode = NullOutputNodes.FindRef(InNodeName))
	{
		return FoundNode;
	}
	return nullptr;
}

TArray<FString> URigMapperDefinitionEditorGraph::GetNodesByType(ERigMapperFeatureType InNodeType) const
{
	TArray<FString> OutNodeNames;
	switch (InNodeType)
	{
	case ERigMapperFeatureType::Input:
		InputNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::WeightedSum:
		WSNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::SDK:
		SDKNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::Multiply:
		MultiplyNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::MathOp:
		MathNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::Output:
		OutputNodes.GenerateKeyArray(OutNodeNames);
		break;
	case ERigMapperFeatureType::NullOutput:
		NullOutputNodes.GenerateKeyArray(OutNodeNames);
		break;
	default:
		break;
	}
	return OutNodeNames;
}

bool URigMapperDefinitionEditorGraph::UpdateNodeNameInMap(const FString& InOldName, const FString& InNewName, const ERigMapperFeatureType InNodeType)
{
	TMap<FString, URigMapperDefinitionEditorGraphNode*>* NodeMap = nullptr;
	switch (InNodeType)
	{
	case ERigMapperFeatureType::WeightedSum: NodeMap = &WSNodes; break;
	case ERigMapperFeatureType::SDK: NodeMap = &SDKNodes; break;
	case ERigMapperFeatureType::Multiply: NodeMap = &MultiplyNodes; break;
	case ERigMapperFeatureType::MathOp: NodeMap = &MathNodes; break;
	case ERigMapperFeatureType::Input: NodeMap = &InputNodes; break;
	case ERigMapperFeatureType::Output: NodeMap = &OutputNodes; break;
	case ERigMapperFeatureType::NullOutput: NodeMap = &NullOutputNodes; break;
	default: break;
	}
	if (!NodeMap)
	{
		return false;
	}
	URigMapperDefinitionEditorGraphNode* FoundNode = NodeMap->FindRef(InOldName);
	if (!FoundNode)
	{
		return false;
	}
	// Remove before Add: FString keys compare case-insensitively, so on a case-only rename
	// ("Jaw" -> "jaw") Add would overwrite the entry and Remove would then delete it.
	NodeMap->Remove(InOldName);
	NodeMap->Add(InNewName, FoundNode);
	return true;
}

bool URigMapperDefinitionEditorGraph::RemoveNodeFromMap(const FString& InNodeName, const ERigMapperFeatureType InNodeType)
{
	switch (InNodeType)
	{
	case ERigMapperFeatureType::WeightedSum:
		WSNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::SDK:
		SDKNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::Multiply:
		MultiplyNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::MathOp:
		MathNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::Input:
		InputNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::Output:
		OutputNodes.Remove(InNodeName);
		break;
	case ERigMapperFeatureType::NullOutput:
		NullOutputNodes.Remove(InNodeName);
		break;
	default:
		return false;
	}
	return true;
}

void URigMapperDefinitionEditorGraph::RebuildNodeMaps()
{
	InputNodes.Reset();
	SDKNodes.Reset();
	WSNodes.Reset();
	MultiplyNodes.Reset();
	MathNodes.Reset();
	OutputNodes.Reset();
	NullOutputNodes.Reset();
	for (UEdGraphNode* Node : Nodes)
	{
		if (URigMapperDefinitionEditorGraphNode* RMNode =
			Cast<URigMapperDefinitionEditorGraphNode>(Node))
		{
			AddNodeToMap(RMNode->GetNodeType(), RMNode->NodeName, RMNode);
		}
	}
}

FVector2D URigMapperDefinitionEditorGraph::GetNextNodeSlotPosition(ERigMapperFeatureType InNodeType) const
{
	constexpr double NodeSpacingY = 25.0;
	constexpr double InputMarginX = 50.0;
	constexpr double OutputMarginX = 50.0;
	constexpr double DefaultOutputOffsetX = 400.0;

	const bool bIsOutput = InNodeType != ERigMapperFeatureType::Input; // Treat all node types except input as output
	
	const TMap<FString, URigMapperDefinitionEditorGraphNode*>& RelevantNodes = bIsOutput ? OutputNodes : InputNodes;
	
	double MaxBottomY = 0.0;
	bool bFoundAny = false;
	
	auto AccumulateMaxY = [&MaxBottomY, &bFoundAny](const TMap<FString, URigMapperDefinitionEditorGraphNode*>& NodeMap)
	{
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : NodeMap)
		{
			const double BottomY = Pair.Value->NodePosY
				+ Pair.Value->GetDimensions().Y
				+ Pair.Value->GetMargin().Y;
			MaxBottomY = FMath::Max(MaxBottomY, BottomY);
			bFoundAny = true;
		}
	};

	AccumulateMaxY(RelevantNodes);
	if (bIsOutput)
	{
		AccumulateMaxY(NullOutputNodes);
	}

	const double PosY = bFoundAny ? MaxBottomY + NodeSpacingY : 0.0;
	double PosX = 0.0;
	if (bIsOutput)
	{
		if (!OutputNodes.IsEmpty())
		{
			PosX = OutputNodes.CreateConstIterator().Value()->NodePosX;
		}
		else if (!NullOutputNodes.IsEmpty())
		{
			PosX = NullOutputNodes.CreateConstIterator().Value()->NodePosX;
		}
		else
		{
			// Because there are no output nodes, derrive position from the righmost input node
			double MaxInputRight = 0.0;
			for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : InputNodes)
			{
				const double RightEdge = Pair.Value->NodePosX + Pair.Value->GetDimensions().X + InputMarginX;
				MaxInputRight = FMath::Max(MaxInputRight, RightEdge);
			}
			PosX = MaxInputRight > 0.0 ? MaxInputRight + OutputMarginX : DefaultOutputOffsetX;
		}
	}
	return FVector2D(PosX, PosY);
}

FVector2D URigMapperDefinitionEditorGraph::GetNextNodeSlotPositionFromNode(const URigMapperDefinitionEditorGraphNode* InNode) const
{
	constexpr double NodeSpacingY = 25.0;
	double PosX = 0.0;
	double PosY = 0.0;
	if (InNode)
	{
		PosX = InNode->GetNodePosX();
		PosY = InNode->GetDimensions().Y + InNode->GetNodePosY() + NodeSpacingY;
	}
	return FVector2D(PosX, PosY);
}

void URigMapperDefinitionEditorGraph::AddNodeToMap(const ERigMapperFeatureType NodeType, const FString& NodeName, URigMapperDefinitionEditorGraphNode* Node)
{
	switch (NodeType)
	{
	case ERigMapperFeatureType::WeightedSum:
		WSNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::SDK:
		SDKNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::Multiply:
		MultiplyNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::MathOp:
		MathNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::Input:
		InputNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::Output:
		OutputNodes.Add(NodeName, Node);
		break;
	case ERigMapperFeatureType::NullOutput:
		NullOutputNodes.Add(NodeName, Node);
		break;
	default:
		break;
	}
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructGraphNodesRec(URigMapperDefinition* Definition, const FString& NodeName, bool bIsOutputNode)
{
	// No need to do anything is node was already created. Output nodes should not be referenced by other nodes and should only get created once.
	if (!bIsOutputNode)
	{
		URigMapperDefinitionEditorGraphNode** ExistingNode = InputNodes.Find(NodeName);
		if (!ExistingNode)
		{
			ExistingNode = WSNodes.Find(NodeName);
		}
		if (!ExistingNode)
		{
			ExistingNode = SDKNodes.Find(NodeName);
		}
		if (!ExistingNode)
		{
			ExistingNode = MathNodes.Find(NodeName);
		}
		if (!ExistingNode)
		{
			ExistingNode = MultiplyNodes.Find(NodeName);
		}
		if (ExistingNode)
		{
			return *ExistingNode;
		}
	}

	// Node was not created (referenced by a previously created node)
	if (bIsOutputNode)
	{
		return ConstructOutputNode(Definition, NodeName);
	}
	if (Definition->Inputs.Contains(NodeName))
	{
		return ConstructGraphNode(NodeName, ERigMapperFeatureType::Input);
	}
	return ConstructFeatureNode(Definition, NodeName);
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructOutputNode(URigMapperDefinition* Definition, const FString& NodeName)
{
	if (const FString* LinkedInputName = Definition->Outputs.Find(NodeName))
	{
		URigMapperDefinitionEditorGraphNode* Node = ConstructGraphNode(NodeName, ERigMapperFeatureType::Output);
		
		if (URigMapperDefinitionEditorGraphNode* LinkedNode = ConstructGraphNodesRec(Definition, *LinkedInputName, false))
		{
			LinkGraphNodes(LinkedNode, Node);
		}
		else
		{
			// Output node is saved without connection.
			UEdGraphPin* InPin = Node->CreateInputPin();
			InPin->bHidden = false;
		}

		return Node;
	}
	return nullptr;
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructFeatureNode(URigMapperDefinition* Definition, const FString& NodeName)
{
	ERigMapperFeatureType FeatureType;

	if (const FRigMapperFeature* Feature = Definition->Features.Find(NodeName, FeatureType))
	{
		if (URigMapperDefinitionEditorGraphNode* Node = ConstructGraphNode(NodeName, FeatureType))
		{
			Node->LoadFromFeature(Feature);
			TArray<FString> FeatureInputNames;
			Feature->GetInputs(FeatureInputNames);

			for (const FString& FeatureInput : FeatureInputNames)
			{
				URigMapperDefinitionEditorGraphNode* LinkedNode = nullptr;
				if (!FeatureInput.IsEmpty())
				{
					LinkedNode = ConstructGraphNodesRec(Definition, FeatureInput, false);
				}
				if (LinkedNode)
				{
					LinkGraphNodes(LinkedNode, Node);
				}
				else
				{
					// Feature node is saved without connected input pin.
					UEdGraphPin* InPin = Node->CreateInputPin();
					InPin->bHidden = false;
				}
			}

			if (FeatureInputNames.Num() == 0)
			{
				Node->CreateInputPin();
			}
			if (FeatureInputNames.Num() <= 1 && FeatureType == ERigMapperFeatureType::Multiply)
			{
				Node->CreateInputPin();
			}

			Node->UpdateNodeFields();
			return Node;
		}
	}
	return nullptr;
}

void URigMapperDefinitionEditorGraph::LinkGraphNodes(URigMapperDefinitionEditorGraphNode* InNode, URigMapperDefinitionEditorGraphNode* OutNode)
{
	if (InNode != OutNode)
	{
		UEdGraphPin* InPin = OutNode->CreateInputPin();
		InPin->bHidden = false;

		UEdGraphPin* OutPin = InNode->GetOutputPin();
		if (!OutPin)
		{
			OutPin = InNode->CreateOutputPin();
			OutPin->bHidden = false;
		}
		if (OutPin)
		{
			OutPin->MakeLinkTo(InPin);
		}
	}
}
		

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::ConstructGraphNode(const FString& NodeName, const ERigMapperFeatureType NodeType)
{
	if (!WeakDefinition.IsValid())
	{
		return nullptr;
	}
	
	constexpr bool bSelectNewNode = false;
	
	URigMapperDefinitionEditorGraphNode* Node = NewObject<URigMapperDefinitionEditorGraphNode>(
		this, GetGraphNodeClassForFeatureType(NodeType), NAME_None, RF_Transactional);
	this->AddNode(Node, /*bUserAction=*/ false, /*bSelectNewNode=*/ bSelectNewNode);
	Node->CreateNewGuid();
	Node->PostPlacedNewNode();

	Node->SetupNode(NodeName, NodeType);
	if (NodeType != ERigMapperFeatureType::NullOutput && NodeType != ERigMapperFeatureType::Output)
	{
		// One output node must be created for non output types, even if node is "hanging".
		UEdGraphPin* OutPin = Node->GetOutputPin();
		if (!OutPin)
		{
			OutPin = Node->CreateOutputPin();
			OutPin->bHidden = false;
		}
	}
	AddNodeToMap(NodeType, NodeName, Node);
	
	return Node;
}


void URigMapperDefinitionEditorGraph::GetExistingNodeNames(const ERigMapperFeatureType InNodeType, TArray<FString>& OutExistingNames)
{
	OutExistingNames.Reset();
	if (InNodeType == ERigMapperFeatureType::Output || InNodeType == ERigMapperFeatureType::NullOutput)
	{
		OutExistingNames.Reserve(OutputNodes.Num() + NullOutputNodes.Num());
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : OutputNodes) { OutExistingNames.Add(Pair.Key); }
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : NullOutputNodes) { OutExistingNames.Add(Pair.Key); }
	}
	else
	{
		OutExistingNames.Reserve(InputNodes.Num() + WSNodes.Num() + SDKNodes.Num() + MultiplyNodes.Num() + MathNodes.Num());
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : InputNodes) { OutExistingNames.Add(Pair.Key); }
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : WSNodes) { OutExistingNames.Add(Pair.Key); }
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : SDKNodes) { OutExistingNames.Add(Pair.Key); }
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : MathNodes) { OutExistingNames.Add(Pair.Key); }
		for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Pair : MultiplyNodes) { OutExistingNames.Add(Pair.Key); }
	}
}

URigMapperDefinitionEditorGraphNode* URigMapperDefinitionEditorGraph::CreateGraphNode(const ERigMapperFeatureType InNodeType, UEdGraphPin* InFromPin, const FVector2f& InLocation, bool bSelectNewNode /*= true*/, const FString InDesiredNodeName)
{
	if (!WeakDefinition.IsValid())
	{
		return nullptr;
	}

	if (!InDesiredNodeName.IsEmpty())
	{
		// DesiredNodeName is expected to be unique. If it is not, no node should be created.
		if (InNodeType == ERigMapperFeatureType::Output || InNodeType == ERigMapperFeatureType::NullOutput)
		{
			if (FindOutputNodeByName(InDesiredNodeName))
			{
				return nullptr;
			}
		}
		else
		{
			if (FindFeatureNodeByName(InDesiredNodeName))
			{
				return nullptr;
			}
		}
	}
	FString FromPinName = TEXT("");
	if (InFromPin && InFromPin->GetOwningNode())
	{
		FromPinName = Cast<URigMapperDefinitionEditorGraphNode>(InFromPin->GetOwningNode())->NodeName;
	}
	URigMapperDefinitionEditorGraphNode* NewNode = NewObject<URigMapperDefinitionEditorGraphNode>(
		this, GetGraphNodeClassForFeatureType(InNodeType), NAME_None, RF_Transactional);
	this->AddNode(NewNode, /*bUserAction=*/ false, /*bSelectNewNode=*/ bSelectNewNode);
	NewNode->CreateNewGuid();
	NewNode->PostPlacedNewNode();
	NewNode->NodePosX = InLocation.X;
	NewNode->NodePosY = InLocation.Y;
	// Create unique feature (node) name.
	FString NodeName = InDesiredNodeName;
	if (NodeName == TEXT(""))
	{
		// Generate new unique node name from pin (if provided).
		if (InNodeType != ERigMapperFeatureType::Input && InNodeType != ERigMapperFeatureType::Output && InNodeType != ERigMapperFeatureType::NullOutput)
		{
			// Only feature types can propagate names in chains.
			NodeName = FromPinName;
		}
		TArray<FString> ExistingNames;
		GetExistingNodeNames(InNodeType, ExistingNames);
		NodeName = FRigMapperUtils::GenerateUniqueFeatureName(ExistingNames, NodeName, InNodeType);
	}
	if (InNodeType != ERigMapperFeatureType::Input && InNodeType != ERigMapperFeatureType::NullOutput)
	{
		UEdGraphPin* InPin = NewNode->CreateInputPin();
		InPin->bHidden = false;
	}
	FString InputNodeName = TEXT("");
	if (InFromPin && InFromPin->Direction == EGPD_Output)
	{
		InputNodeName = FromPinName;
	}
	if (InNodeType != ERigMapperFeatureType::Output && InNodeType != ERigMapperFeatureType::NullOutput)
	{
		UEdGraphPin* OutPin = NewNode->CreateOutputPin();
		OutPin->bHidden = false;
	}
	if (InNodeType == ERigMapperFeatureType::WeightedSum)
	{
		if (URigMapperDefinitionEditorGraphNode_WeightedSum* WsNode = Cast<URigMapperDefinitionEditorGraphNode_WeightedSum>(NewNode))
		{
			WsNode->WeightedInputs.Add(FRigMapperWsInput(InputNodeName, 0.0));
		}
	}
	else if (InNodeType == ERigMapperFeatureType::Multiply)
	{
		// Multiply features require at least 2 inputs.
		UEdGraphPin* InPin = NewNode->CreateInputPin();
		InPin->bHidden = false;
	}
	else if (InNodeType == ERigMapperFeatureType::MathOp)
	{
		if (URigMapperDefinitionEditorGraphNode_MathOp* MathNode = Cast<URigMapperDefinitionEditorGraphNode_MathOp>(NewNode))
		{
			FRigMapperMathInput& MathInput = MathNode->Inputs.AddDefaulted_GetRef();
			MathInput.NodeName = InputNodeName;

			// Default operation (Min) requires 2 inputs
			UEdGraphPin* InPin = NewNode->CreateInputPin();
			InPin->bHidden = false;
			MathNode->Inputs.AddDefaulted();
		}
	}
	NewNode->SetupNode(NodeName, InNodeType);
	AddNodeToMap(InNodeType, NodeName, NewNode);

	if (InFromPin)
	{
		const UEdGraphSchema* GraphSchema = GetSchema();
		if (InFromPin->Direction == EGPD_Output)
		{
			const TArray<UEdGraphPin*>& Pins = NewNode->GetInputPins();
			if (Pins.Num() > 0)
			{
				InFromPin->MakeLinkTo(Pins[0]);
			}
		}
		else
		{
			UEdGraphPin* OutPin = NewNode->GetOutputPin();
			if (OutPin)
			{
				InFromPin->BreakAllPinLinks();
				OutPin->MakeLinkTo(InFromPin);
				Cast<URigMapperDefinitionEditorGraphNode>(InFromPin->GetOwningNode())->RelinkFeature(NodeName, InFromPin);
			}
		}
	}
	NewNode->UpdateNodeFields();
	MarkDefinitionOutOfSync();
	// Notify listeners that new node is created.
	OnGraphStructureUpdated.Broadcast();
	return NewNode;
}

void URigMapperDefinitionEditorGraph::RemoveNodes(const TArray<UEdGraphNode*>& InNodes)
{
	const UEdGraphSchema* GraphSchema = GetSchema();
	Modify();
	bool bDeletedDefinitionNode = false;
	for (UEdGraphNode* Node : InNodes)
	{
		if (!Node)
		{
			continue;
		}
		if (Cast<URigMapperDefinitionEditorGraphNode>(Node))
		{
			bDeletedDefinitionNode = true;
		}
		if (GraphSchema)
		{
			GraphSchema->SafeDeleteNodeFromGraph(this, Node);
		}
		Node->Modify();
		Node->DestroyNode();
	}
	if (bDeletedDefinitionNode)
	{
		MarkDefinitionOutOfSync();
	}
	NotifyGraphChanged();
	OnGraphStructureUpdated.Broadcast();
}

void URigMapperDefinitionEditorGraph::LayoutNodeRec(URigMapperDefinitionEditorGraphNode* InNode, double InputsWidth, double PosY, TArray<URigMapperDefinitionEditorGraphNode*>& LayedOutNodes) const
{
	const int32 NodeMarginX = 25;
	const int32 NodeMarginY = 12;
	
	URigMapperDefinitionEditorGraphNode* LinkedNode = nullptr;
	double SubGraphHeight = 0;
	
	for (UEdGraphPin* InPin : InNode->GetInputPins())
	{ 
		for (const UEdGraphPin* OutPin : InPin->LinkedTo)
		{
			LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(OutPin->GetOwningNode());
			if (!LayedOutNodes.Contains(LinkedNode))
			{
				LayedOutNodes.Add(LinkedNode);

				const double DesiredPosY =  PosY + SubGraphHeight;
				LayoutNodeRec(LinkedNode, InputsWidth, DesiredPosY, LayedOutNodes);
				SubGraphHeight += LinkedNode->GetDimensions().Y + LinkedNode->GetMargin().Y + (LinkedNode->NodePosY - DesiredPosY);
			}

			const double TargetPosX = LinkedNode->NodePosX + LinkedNode->GetDimensions().X + LinkedNode->GetMargin().X; 
			if (TargetPosX > InNode->NodePosX)
			{
				InNode->NodePosX = TargetPosX;
			}
		}
	}
	
	InNode->NodePosY = PosY;

	const FVector2D& Dimensions = InNode->GetDimensions();
	FVector2D Margin = { NodeMarginX, NodeMarginY };
	
	if (InNode->GetNodeType() == ERigMapperFeatureType::Input)
	{
		InNode->NodePosX = 0;
		Margin.X += InputsWidth - Dimensions.X;
	}
	else if (InNode->GetNodeType() == ERigMapperFeatureType::Output)
	{
		Margin.X = 0;
	}
	else if (InNode->GetNodeType() == ERigMapperFeatureType::NullOutput)
	{
		Margin.X = 0;
	}
	else
	{
		InNode->NodePosX = FMath::Max(InNode->NodePosX, InputsWidth);
	}
	if (SubGraphHeight > Dimensions.Y + Margin.Y)
	{
		const double Offset = SubGraphHeight / 2 - (Dimensions.Y + Margin.Y) / 2;

		Margin.Y += Offset;
		InNode->NodePosY += Offset;
	}

	InNode->SetMargin(Margin);
}

void URigMapperDefinitionEditorGraph::LayoutNodes() const
{
	// Layout works off cached node dimensions. Widgets measure themselves, but only once created and
	// visible - until then a node holds the default size and a long title overlaps its neighbors.
	// Pull real sizes from any live widgets before computing positions.
	if (TSharedPtr<SGraphEditor> GraphEditor = SGraphEditor::FindGraphEditorForGraph(this))
	{
		if (SGraphPanel* GraphPanel = GraphEditor->GetGraphPanel())
		{
			for (UEdGraphNode* Node : Nodes)
			{
				URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node);
				if (!RigMapperNode)
				{
					continue;
				}
				if (TSharedPtr<SGraphNode> NodeWidget = GraphPanel->GetNodeWidgetFromGuid(Node->NodeGuid))
				{
					NodeWidget->SlatePrepass();
					RigMapperNode->SetDimensions(NodeWidget->GetDesiredSize());
				}
			}
		}
	}

	// Comments are sized around nodes only when created, so record what each one encloses now and
	// refit it after the nodes move; otherwise the boxes stay put while their contents are rearranged.
	const TArray<TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>> CommentContents = CollectCommentContents();
	RebuiltCommentContents.Reset();

	double InputsMaxWidth = 0;

	const int32 InputMarginX = 50;
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& InputNode : InputNodes)
	{
		const FVector2D& NodeDimensions = InputNode.Value->GetDimensions();

		if (NodeDimensions.X > InputsMaxWidth)
		{
			InputsMaxWidth = NodeDimensions.X;
		}
	}
	InputsMaxWidth += InputMarginX;

	double MaxPosX = 0;
	TArray<URigMapperDefinitionEditorGraphNode*> LayedOutNodes;

	double PosY = 0;
	const int32 SubGraphMarginY = 25;
	
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Output : OutputNodes)
	{
		LayoutNodeRec(Output.Value, InputsMaxWidth, PosY, LayedOutNodes);
		PosY = Output.Value->NodePosY + Output.Value->GetDimensions().Y + Output.Value->GetMargin().Y + SubGraphMarginY;
		if (Output.Value->NodePosX > MaxPosX)
		{
			MaxPosX = Output.Value->NodePosX;
		}
	}
	
	const int32 OutputMarginX = 50;
	for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Output : OutputNodes)
	{
		Output.Value->NodePosX = MaxPosX + OutputMarginX;
		 for (UEdGraphPin* InPin : Output.Value->GetInputPins())
		 {
		 	for (const UEdGraphPin* OutPin : InPin->LinkedTo)
		 	{
		 		URigMapperDefinitionEditorGraphNode* LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(OutPin->GetOwningNode());
				
		 		if (LinkedNode && !LinkedNode->GetInputPins().IsEmpty())
		 		{
		 			LinkedNode->NodePosX = Output.Value->NodePosX - (LinkedNode->GetDimensions().X + LinkedNode->GetMargin().X + OutputMarginX);
		 		}
		 	}
		 }
	}

	// Layout nodes not related to any output
	auto LayoutOrphanNodes = [this, &LayedOutNodes, &PosY, InputsMaxWidth, SubGraphMarginY](const TMap<FString, URigMapperDefinitionEditorGraphNode*>& NodeMap, double OverridePosX = -1.0)
		{
			for (const TPair<FString, URigMapperDefinitionEditorGraphNode*>& Node : NodeMap)
			{
				if (!LayedOutNodes.Contains(Node.Value))
				{
					if (OverridePosX >= 0.0)
					{
						Node.Value->NodePosX = OverridePosX;
					}
					LayoutNodeRec(Node.Value, InputsMaxWidth, PosY, LayedOutNodes);
					PosY = Node.Value->NodePosY + Node.Value->GetDimensions().Y + Node.Value->GetMargin().Y + SubGraphMarginY;
				}
			}
		};

	LayoutOrphanNodes(SDKNodes);
	LayoutOrphanNodes(WSNodes);
	LayoutOrphanNodes(MathNodes);
	LayoutOrphanNodes(MultiplyNodes);
	LayoutOrphanNodes(InputNodes);
	LayoutOrphanNodes(NullOutputNodes, MaxPosX + OutputMarginX);

	for (const TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>& CommentContent : CommentContents)
	{
		URigMapperDefinitionEditorGraphSchema::FitCommentAroundNodes(CommentContent.Key, CommentContent.Value);
	}
}

TArray<TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>> URigMapperDefinitionEditorGraph::CollectCommentContents() const
{
	TArray<TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>> CommentContents;
	for (UEdGraphNode* Node : Nodes)
	{
		UEdGraphNode_Comment* CommentNode = Cast<UEdGraphNode_Comment>(Node);
		if (!CommentNode)
		{
			continue;
		}
		const TArray<FRebuiltNodeKey>* RebuiltKeys = RebuiltCommentContents.Find(CommentNode);
		const FSlateRect CommentRect(CommentNode->NodePosX, CommentNode->NodePosY,
			CommentNode->NodePosX + CommentNode->NodeWidth, CommentNode->NodePosY + CommentNode->NodeHeight);
		TArray<UEdGraphNode*> EnclosedNodes;
		for (UEdGraphNode* OtherNode : Nodes)
		{
			const URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(OtherNode);
			if (!RigMapperNode)
			{
				continue;
			}
			bool bEnclosed = false;
			if (RebuiltKeys)
			{
				// Positions after a rebuild say nothing about the comment, so match the recorded nodes by identity.
				bEnclosed = RebuiltKeys->ContainsByPredicate([RigMapperNode](const FRebuiltNodeKey& Key)
				{
					return Key.Key == RigMapperNode->GetNodeType() && Key.Value.Equals(RigMapperNode->NodeName, ESearchCase::CaseSensitive);
				});
			}
			else
			{
				const FVector2D NodeCenter = FVector2D(RigMapperNode->NodePosX, RigMapperNode->NodePosY) + RigMapperNode->GetDimensions() * 0.5;
				bEnclosed = CommentRect.ContainsPoint(FVector2f(NodeCenter));
			}
			if (bEnclosed)
			{
				EnclosedNodes.Add(OtherNode);
			}
		}
		if (!EnclosedNodes.IsEmpty())
		{
			CommentContents.Emplace(CommentNode, MoveTemp(EnclosedNodes));
		}
	}
	return CommentContents;
}

void URigMapperDefinitionEditorGraph::RemoveDefinitionNodes()
{
	// Comment boxes exist only in the graph, so ConstructNodes cannot recreate them from the definition.
	TArray<UEdGraphNode*> NodesToRemove = Nodes;
	NodesToRemove.RemoveAll([](const UEdGraphNode* Node) { return Node && Node->IsA<UEdGraphNode_Comment>(); });
	
	for (int32 NodeIndex = 0; NodeIndex < NodesToRemove.Num(); ++NodeIndex)
	{
		RemoveNode(NodesToRemove[NodeIndex]);
	}

	Nodes.RemoveAll([](const UEdGraphNode* Node) { return !Node || !Node->IsA<UEdGraphNode_Comment>(); });
	InputNodes.Reset();
	SDKNodes.Reset();
	WSNodes.Reset();
	MultiplyNodes.Reset();
	MathNodes.Reset();
	OutputNodes.Reset();
	NullOutputNodes.Reset();
}
