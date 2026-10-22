// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundCueEditorSubsystem.h"

#include "AssetToolsModule.h"
#include "AudioEditorScriptingUtils.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "EdGraph/EdGraph.h"
#include "Factories/SoundCueFactoryNew.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PropertyAccessCheck.h"
#include "ScopedTransaction.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNode.h"
#include "SoundCueGraph/SoundCueGraphNode.h"
#include "SoundCueGraph/SoundCueGraphNode_Root.h"
#include "SoundCueGraph/SoundCueGraphSchema.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundCueEditorSubsystem)

#define LOCTEXT_NAMESPACE "SoundCueEditorSubsystem"

namespace UE::Audio::SoundCueEditorSubsystem::Private
{
	using namespace UE::Audio::EditorScripting;

	bool IsAddableNodeClass(const UClass* NodeClass)
	{
		return NodeClass
			&& NodeClass->IsChildOf(USoundNode::StaticClass())
			&& !NodeClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists);
	}

	// Must match the Sound Cue palette's filter, which UEFN restricts.
	struct FPaletteClassFilter
	{
		FClassViewerInitializationOptions InitOptions;
		TSharedRef<IClassViewerFilter> ClassFilter;
		TSharedRef<FClassViewerFilterFuncs> FilterFuncs;

		FPaletteClassFilter()
			: ClassFilter(FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer").CreateClassFilter(InitOptions))
			, FilterFuncs(FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer").CreateFilterFuncs())
		{
		}

		bool IsAllowed(const UClass* NodeClass) const
		{
			return ClassFilter->IsClassAllowed(InitOptions, NodeClass, FilterFuncs);
		}
	};

	USoundCueGraphNode* GetGraphNode(const USoundNode* Node)
	{
		return Node ? Cast<USoundCueGraphNode>(Node->GetGraphNode()) : nullptr;
	}

	const USoundCueGraphSchema* GetSchema(const USoundCue* SoundCue)
	{
		return SoundCue->SoundCueGraph ? Cast<USoundCueGraphSchema>(SoundCue->SoundCueGraph->GetSchema()) : nullptr;
	}

	USoundCueGraphNode_Root* FindRootGraphNode(const USoundCue* SoundCue)
	{
		TArray<USoundCueGraphNode_Root*> RootNodes;
		SoundCue->SoundCueGraph->GetNodesOfClass<USoundCueGraphNode_Root>(RootNodes);
		return RootNodes.Num() == 1 && !RootNodes[0]->Pins.IsEmpty() ? RootNodes[0] : nullptr;
	}

	constexpr int32 NewNodeColumnX = -400;
	constexpr int32 NewNodeRowSpacing = 100;
	constexpr int32 LayoutColumnGap = 80;
	constexpr int32 LayoutRowGap = 24;
	constexpr int32 LayoutPinWidthPadding = 96;
	constexpr int32 LayoutTitleHeight = 40;
	constexpr int32 LayoutPinHeight = 26;

	int32 EstimateNodeHeight(const USoundCueGraphNode_Base* GraphNode)
	{
		return LayoutTitleHeight + FMath::Max(GraphNode->GetInputCount(), 1) * LayoutPinHeight;
	}

	struct FSoundCueTreeLayout
	{
		TMap<USoundNode*, int32> Depths;
		TMap<USoundNode*, int32> CenterYs;
		int32 NextTop = 0;

		int32 PlaceSubtree(USoundNode* Node, int32 Depth)
		{
			Depths.Add(Node, Depth);

			TArray<int32> ChildCenters;
			for (USoundNode* Child : Node->ChildNodes)
			{
				if (Child && GetGraphNode(Child) && !Depths.Contains(Child))
				{
					ChildCenters.Add(PlaceSubtree(Child, Depth + 1));
				}
			}

			const int32 Height = EstimateNodeHeight(GetGraphNode(Node));
			int32 CenterY = 0;
			if (ChildCenters.IsEmpty())
			{
				CenterY = NextTop + Height / 2;
				NextTop += Height + LayoutRowGap;
			}
			else
			{
				CenterY = (ChildCenters[0] + ChildCenters.Last()) / 2;
				NextTop = FMath::Max(NextTop, CenterY + Height / 2 + LayoutRowGap);
			}

			CenterYs.Add(Node, CenterY);
			return CenterY;
		}
	};

	bool CanGetProperty(const USoundNode* Node, const FProperty* Property)
	{
		if (UE::PropertyEditor::ShouldEnforceEditorPropertyAccess())
		{
			return UE::PropertyEditor::CheckCanGetProperty(Node, Property).IsAllowed();
		}
		return !EnumHasAnyFlags(PropertyAccessUtil::CanGetPropertyValue(Property), EPropertyAccessResultFlags::PermissionDenied);
	}

	FSoundCueNodeDescription DescribeNode(USoundNode* Node)
	{
		FSoundCueNodeDescription Description;
		Description.Node = Node;
		Description.Title = Node->GetTitle();
		Description.MinChildren = Node->GetMinChildNodes();
		Description.MaxChildren = Node->GetMaxChildNodes();
		Description.Children = Node->ChildNodes;

		if (const USoundCueGraphNode* GraphNode = GetGraphNode(Node))
		{
			Description.Position = FIntPoint(GraphNode->NodePosX, GraphNode->NodePosY);
		}

		for (TFieldIterator<FProperty> It(Node->GetClass()); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Edit) && !Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly | CPF_Transient) && CanGetProperty(Node, Property))
			{
				FString Value;
				Property->ExportTextItem_InContainer(Value, Node, nullptr, Node, PPF_None);
				Description.Properties.Add(Property->GetFName(), MoveTemp(Value));
			}
		}

		return Description;
	}
}

USoundCue* USoundCueEditorSubsystem::CreateSoundCue(const FString& PackagePath, const FString& AssetName)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	FString InternalPackagePath;
	if (!CheckCanCreateAssetClass(TEXT("CreateSoundCue"), USoundCue::StaticClass()) || !CheckCanCreateAsset(TEXT("CreateSoundCue"), PackagePath, AssetName, InternalPackagePath))
	{
		return nullptr;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	USoundCue* SoundCue = Cast<USoundCue>(AssetTools.CreateAsset(AssetName, InternalPackagePath, USoundCue::StaticClass(), NewObject<USoundCueFactoryNew>()));
	if (!SoundCue)
	{
		RaiseError(TEXT("CreateSoundCue"), FString::Printf(TEXT("failed to create a Sound Cue at '%s'"), *ToDisplayPath(InternalPackagePath / AssetName)));
	}
	return SoundCue;
}

TArray<UClass*> USoundCueEditorSubsystem::GetSoundNodeClasses()
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	TArray<UClass*> DerivedClasses;
	GetDerivedClasses(USoundNode::StaticClass(), DerivedClasses, true);

	const FPaletteClassFilter PaletteFilter;
	TArray<UClass*> NodeClasses = DerivedClasses.FilterByPredicate([&PaletteFilter](const UClass* NodeClass) { return IsAddableNodeClass(NodeClass) && PaletteFilter.IsAllowed(NodeClass); });
	NodeClasses.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
	return NodeClasses;
}

TArray<USoundNode*> USoundCueEditorSubsystem::GetNodes(USoundCue* SoundCue)
{
	TArray<USoundNode*> Nodes;
	if (ValidateSoundCue(TEXT("GetNodes"), SoundCue, EAssetAccess::Read))
	{
		for (USoundNode* Node : SoundCue->AllNodes)
		{
			if (Node)
			{
				Nodes.Add(Node);
			}
		}
	}
	return Nodes;
}

USoundNode* USoundCueEditorSubsystem::AddNode(USoundCue* SoundCue, TSubclassOf<USoundNode> NodeClass)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateSoundCue(TEXT("AddNode"), SoundCue, EAssetAccess::Write))
	{
		return nullptr;
	}

	if (!IsAddableNodeClass(NodeClass))
	{
		RaiseError(TEXT("AddNode"), FString::Printf(TEXT("'%s' is not a concrete USoundNode class (see GetSoundNodeClasses)"), *GetNameSafe(NodeClass)));
		return nullptr;
	}

	if (!FPaletteClassFilter().IsAllowed(NodeClass))
	{
		RaiseError(TEXT("AddNode"), FString::Printf(TEXT("'%s' is not allowed in this project's Sound Cues (see GetSoundNodeClasses)"), *NodeClass->GetName()));
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddNode", "Add Sound Cue Node"));
	SoundCue->SoundCueGraph->Modify();
	SoundCue->Modify();

	const int32 NodeIndex = SoundCue->AllNodes.Num();
	USoundNode* NewNode = SoundCue->ConstructSoundNode<USoundNode>(NodeClass, false);
	if (NewNode->GetMaxChildNodes() > 0 && NewNode->ChildNodes.Num() == 0)
	{
		NewNode->CreateStartingConnectors();
	}

	if (USoundCueGraphNode* GraphNode = GetGraphNode(NewNode))
	{
		GraphNode->NodePosX = NewNodeColumnX;
		GraphNode->NodePosY = NewNodeRowSpacing * NodeIndex;
	}

	FinishEdit(SoundCue);
	return NewNode;
}

void USoundCueEditorSubsystem::RemoveNode(USoundCue* SoundCue, USoundNode* Node)
{
	if (!ValidateNodeInSoundCue(TEXT("RemoveNode"), SoundCue, Node))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveNode", "Remove Sound Cue Node"));
	SoundCue->SoundCueGraph->Modify();
	SoundCue->Modify();

	FBlueprintEditorUtils::RemoveNode(nullptr, Node->GetGraphNode(), true);
	SoundCue->CompileSoundNodesFromGraphNodes();
	SoundCue->AllNodes.Remove(Node);

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::SetRootNode(USoundCue* SoundCue, USoundNode* Node)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateNodeInSoundCue(TEXT("SetRootNode"), SoundCue, Node))
	{
		return;
	}

	USoundCueGraphNode_Root* RootNode = FindRootGraphNode(SoundCue);
	if (!RootNode)
	{
		RaiseError(TEXT("SetRootNode"), FString::Printf(TEXT("'%s' has no output node in its graph"), *ToDisplayPath(SoundCue)));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetRootNode", "Set Sound Cue Root Node"));
	SoundCue->SoundCueGraph->Modify();
	SoundCue->Modify();

	GetSchema(SoundCue)->TryCreateConnection(RootNode->Pins[0], GetGraphNode(Node)->GetOutputPin());

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::ConnectNodes(USoundCue* SoundCue, USoundNode* ParentNode, USoundNode* ChildNode, int32 ChildIndex)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateNodeInSoundCue(TEXT("ConnectNodes"), SoundCue, ParentNode) || !ValidateNodeInSoundCue(TEXT("ConnectNodes"), SoundCue, ChildNode))
	{
		return;
	}

	if (ParentNode == ChildNode)
	{
		RaiseError(TEXT("ConnectNodes"), TEXT("a node cannot be connected to itself"));
		return;
	}

	TArray<USoundNode*> ChildSubtree;
	ChildNode->GetAllNodes(ChildSubtree);
	if (ChildSubtree.Contains(ParentNode))
	{
		RaiseError(TEXT("ConnectNodes"), FString::Printf(TEXT("connecting '%s' under '%s' would create a loop"), *ChildNode->GetName(), *ParentNode->GetName()));
		return;
	}

	if (!ValidateChildIndex(TEXT("ConnectNodes"), ParentNode, ChildIndex))
	{
		return;
	}

	const USoundCueGraphSchema* Schema = GetSchema(SoundCue);
	USoundCueGraphNode* ParentGraphNode = GetGraphNode(ParentNode);
	UEdGraphPin* OutputPin = GetGraphNode(ChildNode)->GetOutputPin();
	if (ChildIndex < ParentGraphNode->GetInputCount())
	{
		const FPinConnectionResponse Response = Schema->CanCreateConnection(ParentGraphNode->GetInputPin(ChildIndex), OutputPin);
		if (Response.Response == CONNECT_RESPONSE_DISALLOW)
		{
			RaiseError(TEXT("ConnectNodes"), Response.Message.ToString());
			return;
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("ConnectNodes", "Connect Sound Cue Nodes"));
	SoundCue->SoundCueGraph->Modify();
	SoundCue->Modify();

	Schema->TryCreateConnection(FindOrAddInputPin(ParentNode, ChildIndex), OutputPin);

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::DisconnectChild(USoundCue* SoundCue, USoundNode* ParentNode, int32 ChildIndex)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateNodeInSoundCue(TEXT("DisconnectChild"), SoundCue, ParentNode))
	{
		return;
	}

	USoundCueGraphNode* GraphNode = GetGraphNode(ParentNode);
	if (ChildIndex < 0 || ChildIndex >= GraphNode->GetInputCount())
	{
		RaiseError(TEXT("DisconnectChild"), FString::Printf(TEXT("'%s' has no input %d (it has %d)"), *ParentNode->GetName(), ChildIndex, GraphNode->GetInputCount()));
		return;
	}

	UEdGraphPin* InputPin = GraphNode->GetInputPin(ChildIndex);
	if (InputPin->LinkedTo.IsEmpty())
	{
		RaiseError(TEXT("DisconnectChild"), FString::Printf(TEXT("input %d of '%s' is not connected"), ChildIndex, *ParentNode->GetName()));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("DisconnectChild", "Disconnect Sound Cue Node"));
	SoundCue->SoundCueGraph->Modify();
	SoundCue->Modify();

	GetSchema(SoundCue)->BreakPinLinks(*InputPin, true);

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::AddNodeInput(USoundCue* SoundCue, USoundNode* Node)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateNodeInSoundCue(TEXT("AddNodeInput"), SoundCue, Node))
	{
		return;
	}

	USoundCueGraphNode* GraphNode = GetGraphNode(Node);
	if (!GraphNode->CanAddInputPin())
	{
		RaiseError(TEXT("AddNodeInput"), FString::Printf(TEXT("'%s' already has its maximum of %d inputs"), *Node->GetName(), Node->GetMaxChildNodes()));
		return;
	}

	GraphNode->AddInputPin();

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::RemoveNodeInput(USoundCue* SoundCue, USoundNode* Node, int32 InputIndex)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateNodeInSoundCue(TEXT("RemoveNodeInput"), SoundCue, Node))
	{
		return;
	}

	USoundCueGraphNode* GraphNode = GetGraphNode(Node);
	if (InputIndex < 0 || InputIndex >= GraphNode->GetInputCount())
	{
		RaiseError(TEXT("RemoveNodeInput"), FString::Printf(TEXT("'%s' has no input %d (it has %d)"), *Node->GetName(), InputIndex, GraphNode->GetInputCount()));
		return;
	}

	if (GraphNode->GetInputCount() <= Node->GetMinChildNodes())
	{
		RaiseError(TEXT("RemoveNodeInput"), FString::Printf(TEXT("'%s' needs at least %d inputs"), *Node->GetName(), Node->GetMinChildNodes()));
		return;
	}

	GraphNode->RemoveInputPin(GraphNode->GetInputPin(InputIndex));

	FinishEdit(SoundCue);
}

void USoundCueEditorSubsystem::LayoutSoundCue(USoundCue* SoundCue)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateSoundCue(TEXT("LayoutSoundCue"), SoundCue, EAssetAccess::Write))
	{
		return;
	}

	const USoundCueGraphNode_Root* RootNode = FindRootGraphNode(SoundCue);
	if (!RootNode)
	{
		RaiseError(TEXT("LayoutSoundCue"), FString::Printf(TEXT("'%s' has no output node in its graph"), *ToDisplayPath(SoundCue)));
		return;
	}

	FSoundCueTreeLayout Layout;
	if (SoundCue->FirstNode && GetGraphNode(SoundCue->FirstNode))
	{
		Layout.PlaceSubtree(SoundCue->FirstNode, 0);
	}

	TSet<const USoundNode*> NodesWithParent;
	TArray<USoundNode*> UnconnectedNodes;
	for (USoundNode* Node : SoundCue->AllNodes)
	{
		if (Node && GetGraphNode(Node))
		{
			for (const USoundNode* Child : Node->ChildNodes)
			{
				NodesWithParent.Add(Child);
			}
			if (!Layout.Depths.Contains(Node))
			{
				UnconnectedNodes.Add(Node);
			}
		}
	}
	UnconnectedNodes.StableSort([&NodesWithParent](const USoundNode& A, const USoundNode& B) { return !NodesWithParent.Contains(&A) && NodesWithParent.Contains(&B); });

	bool bPlacedFirstUnconnectedNode = false;
	for (USoundNode* Node : UnconnectedNodes)
	{
		if (!Layout.Depths.Contains(Node))
		{
			if (!bPlacedFirstUnconnectedNode)
			{
				Layout.NextTop += LayoutRowGap * 4;
				bPlacedFirstUnconnectedNode = true;
			}
			Layout.PlaceSubtree(Node, 0);
		}
	}

	TArray<int32> ColumnWidths;
	for (const TPair<USoundNode*, int32>& NodeDepth : Layout.Depths)
	{
		if (ColumnWidths.Num() <= NodeDepth.Value)
		{
			ColumnWidths.SetNumZeroed(NodeDepth.Value + 1);
		}
		ColumnWidths[NodeDepth.Value] = FMath::Max(ColumnWidths[NodeDepth.Value], GetGraphNode(NodeDepth.Key)->EstimateNodeWidth() + LayoutPinWidthPadding);
	}

	TArray<int32> ColumnXs;
	int32 ColumnX = RootNode->NodePosX;
	for (const int32 ColumnWidth : ColumnWidths)
	{
		ColumnX -= ColumnWidth + LayoutColumnGap;
		ColumnXs.Add(ColumnX);
	}

	const int32 RootCenterY = RootNode->NodePosY + EstimateNodeHeight(RootNode) / 2;
	const int32* FirstNodeCenterY = SoundCue->FirstNode ? Layout.CenterYs.Find(SoundCue->FirstNode) : nullptr;
	const int32 OffsetY = RootCenterY - (FirstNodeCenterY ? *FirstNodeCenterY : 0);

	const FScopedTransaction Transaction(LOCTEXT("LayoutSoundCue", "Layout Sound Cue"));
	SoundCue->SoundCueGraph->Modify();

	for (const TPair<USoundNode*, int32>& NodeDepth : Layout.Depths)
	{
		USoundCueGraphNode* GraphNode = GetGraphNode(NodeDepth.Key);
		GraphNode->Modify();
		GraphNode->NodePosX = ColumnXs[NodeDepth.Value];
		GraphNode->NodePosY = Layout.CenterYs[NodeDepth.Key] + OffsetY - EstimateNodeHeight(GraphNode) / 2;
	}

	SoundCue->MarkPackageDirty();
	SoundCue->SoundCueGraph->NotifyGraphChanged();
}

FSoundCueDescription USoundCueEditorSubsystem::DescribeSoundCue(USoundCue* SoundCue)
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	FSoundCueDescription Description;
	if (!ValidateSoundCue(TEXT("DescribeSoundCue"), SoundCue, EAssetAccess::Read))
	{
		return Description;
	}

	Description.Asset = ToDisplayPath(SoundCue);
	Description.Root = SoundCue->FirstNode;
	Description.VolumeMultiplier = SoundCue->VolumeMultiplier;
	Description.PitchMultiplier = SoundCue->PitchMultiplier;
	Description.Duration = SoundCue->GetDuration();

	for (USoundNode* Node : SoundCue->AllNodes)
	{
		if (Node)
		{
			Description.Nodes.Add(DescribeNode(Node));
		}
	}
	return Description;
}

bool USoundCueEditorSubsystem::ValidateSoundCue(const TCHAR* FunctionName, const USoundCue* SoundCue, EAssetAccess Access) const
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!SoundCue)
	{
		RaiseError(FunctionName, TEXT("SoundCue must not be null"));
		return false;
	}

	const bool bCanAccess = Access == EAssetAccess::Write ? CheckCanWriteAsset(FunctionName, SoundCue) : CheckCanReadAsset(FunctionName, SoundCue);
	if (!bCanAccess)
	{
		return false;
	}

	if (!GetSchema(SoundCue))
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no Sound Cue graph"), *ToDisplayPath(SoundCue)));
		return false;
	}

	return true;
}

bool USoundCueEditorSubsystem::ValidateNodeInSoundCue(const TCHAR* FunctionName, const USoundCue* SoundCue, const USoundNode* Node) const
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (!ValidateSoundCue(FunctionName, SoundCue, EAssetAccess::Write))
	{
		return false;
	}

	if (!Node)
	{
		RaiseError(FunctionName, TEXT("node must not be null"));
		return false;
	}

	if (!SoundCue->AllNodes.Contains(Node) || !GetGraphNode(Node))
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' is not a node in '%s'"), *Node->GetName(), *ToDisplayPath(SoundCue)));
		return false;
	}

	return true;
}

bool USoundCueEditorSubsystem::ValidateChildIndex(const TCHAR* FunctionName, const USoundNode* ParentNode, int32 ChildIndex) const
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	if (ChildIndex < 0 || ChildIndex >= ParentNode->GetMaxChildNodes())
	{
		RaiseError(FunctionName, FString::Printf(TEXT("child index %d is out of range for '%s' (max children %d)"), ChildIndex, *ParentNode->GetName(), ParentNode->GetMaxChildNodes()));
		return false;
	}
	return true;
}

UEdGraphPin* USoundCueEditorSubsystem::FindOrAddInputPin(USoundNode* ParentNode, int32 ChildIndex) const
{
	using namespace UE::Audio::SoundCueEditorSubsystem::Private;

	USoundCueGraphNode* GraphNode = GetGraphNode(ParentNode);
	while (GraphNode->GetInputCount() <= ChildIndex)
	{
		GraphNode->CreateInputPin();
	}
	return GraphNode->GetInputPin(ChildIndex);
}

void USoundCueEditorSubsystem::FinishEdit(USoundCue* SoundCue) const
{
	SoundCue->CompileSoundNodesFromGraphNodes();
	SoundCue->PostEditChange();
	SoundCue->MarkPackageDirty();
	SoundCue->SoundCueGraph->NotifyGraphChanged();
}

#undef LOCTEXT_NAMESPACE
