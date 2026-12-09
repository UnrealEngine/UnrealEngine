// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BehaviorTreeToolset.h"

#include "AIGraphTypes.h"
#include "AssetToolsModule.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTreeFactory.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BlackboardDataFactory.h"
#include "IAssetTools.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Modules/ModuleManager.h"
#include "Scripting/BehaviorTreeEditingSubsystem.h"
#include "Scripting/BlackboardEditingSubsystem.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BehaviorTreeToolset)

namespace
{
	UBehaviorTreeGraph* GetBTGraph(UBehaviorTree* BehaviorTree)
	{
		return BehaviorTree ? Cast<UBehaviorTreeGraph>(BehaviorTree->BTGraph) : nullptr;
	}

	UBehaviorTreeGraphNode_Root* GetRoot(UBehaviorTree* BehaviorTree)
	{
		UBehaviorTreeGraph* Graph = GetBTGraph(BehaviorTree);
		if (!Graph)
		{
			return nullptr;
		}
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UBehaviorTreeGraphNode_Root* Root = Cast<UBehaviorTreeGraphNode_Root>(Node))
			{
				return Root;
			}
		}
		return nullptr;
	}

	// Blackboard-key selector helpers, shared by GetAllowedBlackboardKeys and SetNodeBlackboardKey.

	FStructProperty* FindKeySelectorProperty(const UBTNode* Node, FName SelectorPropertyName)
	{
		FStructProperty* Prop = FindFProperty<FStructProperty>(Node->GetClass(), SelectorPropertyName);
		return (Prop && Prop->Struct == FBlackboardKeySelector::StaticStruct()) ? Prop : nullptr;
	}

	FString ListKeySelectorNames(const UClass* NodeClass)
	{
		TArray<FString> Names;
		for (TFieldIterator<FStructProperty> It(NodeClass); It; ++It)
		{
			if (It->Struct == FBlackboardKeySelector::StaticStruct())
			{
				Names.Add(It->GetName());
			}
		}
		return Names.Num() ? FString::Join(Names, TEXT(", ")) : TEXT("none");
	}

	// Whether a key of KeyType passes the selector's type filter, matching the editor dropdown's rule:
	// an empty AllowedTypes accepts any key, otherwise the key must satisfy one of the filters.
	bool IsKeyAllowedBySelector(const FBlackboardKeySelector& Selector, const UBlackboardKeyType& KeyType)
	{
		if (Selector.AllowedTypes.Num() == 0)
		{
			return true;
		}
		for (const TObjectPtr<UBlackboardKeyType>& Filter : Selector.AllowedTypes)
		{
			if (Filter && KeyType.IsAllowedByFilter(Filter))
			{
				return true;
			}
		}
		return false;
	}
}

// ------------------------------------------------------------------ //
// Asset
// ------------------------------------------------------------------ //

UBehaviorTree* UBehaviorTreeToolset::CreateBehaviorTree(const FDirectoryPath& FolderPath, const FString& AssetName)
{
	if (FolderPath.Path.IsEmpty() || AssetName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateBehaviorTree: FolderPath and AssetName are required."));
		return nullptr;
	}

	if (!UToolsetLibrary::ValidateAssetPath(FolderPath.Path))
	{
		return nullptr;
	}

	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
	UBehaviorTreeFactory* Factory = NewObject<UBehaviorTreeFactory>();
	UObject* NewAsset = AssetToolsModule.Get().CreateAsset(AssetName, FolderPath.Path, UBehaviorTree::StaticClass(), Factory);
	UBehaviorTree* BehaviorTree = Cast<UBehaviorTree>(NewAsset);
	if (!BehaviorTree)
	{
		return nullptr;
	}

	// Mirror FBehaviorTreeEditor::RestoreBehaviorTree's graph setup so the asset is editable
	// immediately without needing the BT editor window to be opened.
	const FName GraphName(TEXT("BehaviorTree"));
	const TSubclassOf<UEdGraphSchema> SchemaClass = GetDefault<UBehaviorTreeGraph>(UBehaviorTreeGraph::StaticClass())->Schema;
	BehaviorTree->BTGraph = FBlueprintEditorUtils::CreateNewGraph(
		BehaviorTree, GraphName, UBehaviorTreeGraph::StaticClass(), SchemaClass);

	UBehaviorTreeGraph* MyGraph = Cast<UBehaviorTreeGraph>(BehaviorTree->BTGraph);
	if (MyGraph)
	{
		const UEdGraphSchema* Schema = MyGraph->GetSchema();
		Schema->CreateDefaultNodesForGraph(*MyGraph);
		MyGraph->OnCreated();
		MyGraph->Initialize();
		MyGraph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags | UBehaviorTreeGraph::KeepRebuildCounter);
	}

	BehaviorTree->MarkPackageDirty();
	return BehaviorTree;
}

void UBehaviorTreeToolset::SetBlackboard(UBehaviorTree* BehaviorTree, UBlackboardData* Blackboard)
{
	if (!BehaviorTree)
	{
		return;
	}
	UBehaviorTreeGraphNode_Root* Root = GetRoot(BehaviorTree);
	if (!Root)
	{
		// No graph yet: assign directly. The next graph creation copies it back via the root's PostPlacedNewNode.
		BehaviorTree->BlackboardAsset = Blackboard;
	}
	else
	{
		Root->Modify();
		Root->BlackboardAsset = Blackboard;
		Root->UpdateBlackboard();
	}
	BehaviorTree->MarkPackageDirty();
}

UBehaviorTreeGraphNode* UBehaviorTreeToolset::GetRootGraphNode(UBehaviorTree* BehaviorTree)
{
	return UBehaviorTreeEditingSubsystem::GetRootGraphNode(BehaviorTree);
}

// ------------------------------------------------------------------ //
// Composites / Tasks
// ------------------------------------------------------------------ //

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddRootComposite(UBehaviorTree* BehaviorTree, TSubclassOf<UBTCompositeNode> CompositeClass)
{
	return UBehaviorTreeEditingSubsystem::AddRootComposite(BehaviorTree, CompositeClass);
}

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddComposite(UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTCompositeNode> CompositeClass, int32 Index)
{
	return UBehaviorTreeEditingSubsystem::AddComposite(Parent, CompositeClass, Index);
}

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddTask(UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTTaskNode> TaskClass, int32 Index)
{
	return UBehaviorTreeEditingSubsystem::AddTask(Parent, TaskClass, Index);
}

void UBehaviorTreeToolset::MoveGraphNode(UBehaviorTreeGraphNode* Parent, UBehaviorTreeGraphNode* Child, int32 NewIndex)
{
	UBehaviorTreeEditingSubsystem::MoveGraphNode(Parent, Child, NewIndex);
}

void UBehaviorTreeToolset::RemoveGraphNode(UBehaviorTreeGraphNode* Node)
{
	UBehaviorTreeEditingSubsystem::RemoveGraphNode(Node);
}

// ------------------------------------------------------------------ //
// Decorators / Services
// ------------------------------------------------------------------ //

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddDecorator(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index)
{
	return UBehaviorTreeEditingSubsystem::AddDecorator(Owner, DecoratorClass, Index);
}

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddService(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTService> ServiceClass, int32 Index)
{
	return UBehaviorTreeEditingSubsystem::AddService(Owner, ServiceClass, Index);
}

UBehaviorTreeGraphNode* UBehaviorTreeToolset::AddRootDecorator(UBehaviorTree* BehaviorTree, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index)
{
	return UBehaviorTreeEditingSubsystem::AddRootDecorator(BehaviorTree, DecoratorClass, Index);
}

namespace
{
	// The toolset names the owner too; the subsystem resolves it from the subnode, so the pair must agree.
	bool CheckSubnodeOwner(const UBehaviorTreeGraphNode* Owner, const UBehaviorTreeGraphNode* Subnode)
	{
		if (!Owner || !Subnode)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Owner and Subnode are required."));
			return false;
		}
		if (!Owner->SubNodes.Contains(Subnode))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a decorator or service of %s.")
				, *Subnode->GetName(), *Owner->GetName()));
			return false;
		}
		return true;
	}
}

void UBehaviorTreeToolset::RemoveSubnode(UBehaviorTreeGraphNode* Owner, UBehaviorTreeGraphNode* Subnode)
{
	if (CheckSubnodeOwner(Owner, Subnode))
	{
		UBehaviorTreeEditingSubsystem::RemoveSubnode(Subnode);
	}
}

void UBehaviorTreeToolset::MoveSubnode(UBehaviorTreeGraphNode* Owner, UBehaviorTreeGraphNode* Subnode, int32 Index)
{
	if (CheckSubnodeOwner(Owner, Subnode))
	{
		UBehaviorTreeEditingSubsystem::MoveSubnode(Subnode, Owner, Index);
	}
}

// ------------------------------------------------------------------ //
// Read / traverse
// ------------------------------------------------------------------ //

UBlackboardData* UBehaviorTreeToolset::GetBlackboard(UBehaviorTree* BehaviorTree)
{
	return BehaviorTree ? BehaviorTree->GetBlackboardAsset() : nullptr;
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeToolset::GetChildGraphNodes(UBehaviorTreeGraphNode* Parent)
{
	return UBehaviorTreeEditingSubsystem::GetChildGraphNodes(Parent);
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeToolset::GetDecoratorGraphNodes(UBehaviorTreeGraphNode* Owner)
{
	return UBehaviorTreeEditingSubsystem::GetDecoratorGraphNodes(Owner);
}

TArray<UBehaviorTreeGraphNode*> UBehaviorTreeToolset::GetServiceGraphNodes(UBehaviorTreeGraphNode* Owner)
{
	return UBehaviorTreeEditingSubsystem::GetServiceGraphNodes(Owner);
}

UBTNode* UBehaviorTreeToolset::GetNodeInstance(UBehaviorTreeGraphNode* Node)
{
	return UBehaviorTreeEditingSubsystem::GetNodeInstance(Node);
}

UBehaviorTree* UBehaviorTreeToolset::GetSubtree(UBTNode* Node)
{
	return UBehaviorTreeEditingSubsystem::GetSubtree(Node);
}

// ------------------------------------------------------------------ //
// Blackboard
// ------------------------------------------------------------------ //

UBlackboardData* UBehaviorTreeToolset::CreateBlackboardData(const FDirectoryPath& FolderPath, const FString& AssetName)
{
	if (FolderPath.Path.IsEmpty() || AssetName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateBlackboardData: FolderPath and AssetName are required."));
		return nullptr;
	}

	if (!UToolsetLibrary::ValidateAssetPath(FolderPath.Path))
	{
		return nullptr;
	}

	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
	UBlackboardDataFactory* Factory = NewObject<UBlackboardDataFactory>();
	UObject* NewAsset = AssetToolsModule.Get().CreateAsset(AssetName, FolderPath.Path, UBlackboardData::StaticClass(), Factory);
	return Cast<UBlackboardData>(NewAsset);
}

FBlackboardKeyInfo UBehaviorTreeToolset::AddBlackboardKey(
	UBlackboardData* Blackboard
	, FName KeyName
	, TSubclassOf<UBlackboardKeyType> KeyType
	, bool bInstanceSynced)
{
	// the script copy AddKey returns is transient, and an AI tool call passes objects on as paths only
	return UBlackboardEditingSubsystem::AddKey(Blackboard, KeyName, KeyType, bInstanceSynced)
		? UBlackboardEditingSubsystem::GetKeyInfo(Blackboard, KeyName)
		: FBlackboardKeyInfo();
}

void UBehaviorTreeToolset::RemoveBlackboardKey(UBlackboardData* Blackboard, FName KeyName)
{
	UBlackboardEditingSubsystem::RemoveKey(Blackboard, KeyName);
}

TArray<FName> UBehaviorTreeToolset::GetBlackboardKeyNames(UBlackboardData* Blackboard)
{
	return UBlackboardEditingSubsystem::GetKeyNames(Blackboard);
}

TArray<FName> UBehaviorTreeToolset::GetAllowedBlackboardKeys(UBTNode* Node, FName SelectorPropertyName)
{
	TArray<FName> Result;
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetAllowedBlackboardKeys: Node is null."));
		return Result;
	}

	FStructProperty* SelectorProp = FindKeySelectorProperty(Node, SelectorPropertyName);
	if (!SelectorProp)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetAllowedBlackboardKeys: %s has no blackboard-key selector named '%s'. Available selectors: %s."),
			*GetNameSafe(Node->GetClass()), *SelectorPropertyName.ToString(), *ListKeySelectorNames(Node->GetClass())));
		return Result;
	}

	UBehaviorTree* Tree = Node->GetTypedOuter<UBehaviorTree>();
	UBlackboardData* Blackboard = Tree ? Tree->GetBlackboardAsset() : nullptr;
	if (!Blackboard)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetAllowedBlackboardKeys: the node's tree has no blackboard; call SetBlackboard first."));
		return Result;
	}

	// Walk the blackboard and its parents, keeping the keys the selector's filter accepts - the same
	// set the editor's key dropdown offers.
	const FBlackboardKeySelector& Selector = *SelectorProp->ContainerPtrToValuePtr<FBlackboardKeySelector>(Node);
	for (const UBlackboardData* It = Blackboard; It; It = It->Parent)
	{
		for (const FBlackboardEntry& Entry : It->Keys)
		{
			if (Entry.KeyType && IsKeyAllowedBySelector(Selector, *Entry.KeyType))
			{
				Result.AddUnique(Entry.EntryName);
			}
		}
	}
	return Result;
}

void UBehaviorTreeToolset::SetNodeBlackboardKey(UBTNode* Node, FName SelectorPropertyName, FName KeyName)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetNodeBlackboardKey: Node is null."));
		return;
	}

	FStructProperty* SelectorProp = FindKeySelectorProperty(Node, SelectorPropertyName);
	if (!SelectorProp)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetNodeBlackboardKey: %s has no blackboard-key selector named '%s'. Available selectors: %s."),
			*GetNameSafe(Node->GetClass()), *SelectorPropertyName.ToString(), *ListKeySelectorNames(Node->GetClass())));
		return;
	}

	UBehaviorTree* Tree = Node->GetTypedOuter<UBehaviorTree>();
	UBlackboardData* Blackboard = Tree ? Tree->GetBlackboardAsset() : nullptr;
	if (!Blackboard)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetNodeBlackboardKey: the node's tree has no blackboard; call SetBlackboard first."));
		return;
	}

	FBlackboardKeySelector& Selector = *SelectorProp->ContainerPtrToValuePtr<FBlackboardKeySelector>(Node);

	// Validate before mutating so a rejected key leaves the selector untouched.
	if (!KeyName.IsNone())
	{
		const FBlackboardEntry* Entry = Blackboard->GetKey(Blackboard->GetKeyID(KeyName));
		if (!Entry || !Entry->KeyType)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("SetNodeBlackboardKey: key '%s' not found in blackboard '%s'. Call GetBlackboardKeyNames()."),
				*KeyName.ToString(), *GetNameSafe(Blackboard)));
			return;
		}
		if (!IsKeyAllowedBySelector(Selector, *Entry->KeyType))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("SetNodeBlackboardKey: key '%s' (%s) is not accepted by the '%s' selector. Call GetAllowedBlackboardKeys()."),
				*KeyName.ToString(), *GetNameSafe(Entry->KeyType->GetClass()), *SelectorPropertyName.ToString()));
			return;
		}
	}

	Node->Modify();
	// SelectedKeyID/Type are a transient cache derived from the name; resolve from the name rather than
	// writing a raw id. None clears it.
	Selector.SelectedKeyName = KeyName;
	Selector.InvalidateResolvedKey();
	if (!KeyName.IsNone())
	{
		Selector.ResolveSelectedKey(*Blackboard);
	}

#if WITH_EDITOR
	// Rebuild any cached, name-derived state (e.g. a decorator's description) through the node's normal edit path.
	if (FProperty* NameProp = FindFProperty<FProperty>(FBlackboardKeySelector::StaticStruct(), GET_MEMBER_NAME_CHECKED(FBlackboardKeySelector, SelectedKeyName)))
	{
		FPropertyChangedEvent ChangeEvent(NameProp);
		Node->PostEditChangeProperty(ChangeEvent);
	}
#endif

	Tree->MarkPackageDirty();
}

bool UBehaviorTreeToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
