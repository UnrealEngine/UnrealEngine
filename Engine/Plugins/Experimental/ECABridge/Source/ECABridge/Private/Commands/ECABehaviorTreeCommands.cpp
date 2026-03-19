// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECABehaviorTreeCommands.h"
#include "Commands/ECACommand.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Composites/BTComposite_SimpleParallel.h"

// Register the commands
REGISTER_ECA_COMMAND(FECACommand_GetBehaviorTreeInfo)
REGISTER_ECA_COMMAND(FECACommand_GetBlackboardInfo)

//------------------------------------------------------------------------------
// SerializeBlackboardData — serialize blackboard keys including parent chain
// (file-scoped helper shared by GetBehaviorTreeInfo and GetBlackboardInfo)
//------------------------------------------------------------------------------

static TSharedPtr<FJsonObject> SerializeBlackboardData(UBlackboardData* BBData)
{
	if (!BBData)
	{
		return MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetStringField(TEXT("asset_path"), BBData->GetPathName());
	Obj->SetStringField(TEXT("asset_name"), BBData->GetName());

	// Walk parent chain so we include inherited keys (parents first)
	TArray<UBlackboardData*> DataChain;
	UBlackboardData* Current = BBData;
	while (Current)
	{
		DataChain.Insert(Current, 0);
		Current = Current->Parent;
	}

	if (BBData->Parent)
	{
		Obj->SetStringField(TEXT("parent_asset"), BBData->Parent->GetPathName());
	}

	TArray<TSharedPtr<FJsonValue>> KeysArray;
	for (UBlackboardData* Data : DataChain)
	{
		if (!Data)
		{
			continue;
		}
		
		bool bIsInherited = (Data != BBData);
		for (const FBlackboardEntry& Entry : Data->Keys)
		{
			TSharedPtr<FJsonObject> KeyObj = MakeShared<FJsonObject>();
			KeyObj->SetStringField(TEXT("name"), Entry.EntryName.ToString());
			KeyObj->SetStringField(TEXT("type"), Entry.KeyType ? Entry.KeyType->GetClass()->GetName() : TEXT("None"));
			KeyObj->SetBoolField(TEXT("instance_synced"), Entry.bInstanceSynced != 0);
			if (bIsInherited)
			{
				KeyObj->SetBoolField(TEXT("inherited"), true);
			}
#if WITH_EDITORONLY_DATA
			if (!Entry.EntryDescription.IsEmpty())
			{
				KeyObj->SetStringField(TEXT("description"), Entry.EntryDescription);
			}
			if (!Entry.EntryCategory.IsNone())
			{
				KeyObj->SetStringField(TEXT("category"), Entry.EntryCategory.ToString());
			}
#endif
			KeysArray.Add(MakeShared<FJsonValueObject>(KeyObj));
		}
	}

	Obj->SetArrayField(TEXT("keys"), KeysArray);
	Obj->SetNumberField(TEXT("key_count"), KeysArray.Num());

	return Obj;
}

//------------------------------------------------------------------------------
// GetBehaviorTreeInfo
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetBehaviorTreeInfo::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	int32 MaxDepth = -1;
	GetIntParam(Params, TEXT("max_depth"), MaxDepth, /*bRequired=*/false);

	// Load the behavior tree asset
	UBehaviorTree* BT = LoadObject<UBehaviorTree>(nullptr, *AssetPath);
	if (!BT)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Behavior Tree not found: %s"), *AssetPath));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("asset_name"), BT->GetName());
	Result->SetStringField(TEXT("asset_class"), TEXT("BehaviorTree"));

	// Serialize blackboard
	if (BT->BlackboardAsset)
	{
		Result->SetObjectField(TEXT("blackboard"), SerializeBlackboardData(BT->BlackboardAsset));
	}

	// Serialize root decorators (if any — used by subtrees)
	if (BT->RootDecorators.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> RootDecArray;
		for (UBTDecorator* Dec : BT->RootDecorators)
		{
			if (Dec)
			{
				RootDecArray.Add(MakeShared<FJsonValueObject>(SerializeNode(Dec)));
			}
		}
		Result->SetArrayField(TEXT("root_decorators"), RootDecArray);
	}

	// Serialize the node tree
	if (BT->RootNode)
	{
		Result->SetObjectField(TEXT("root"), SerializeCompositeNode(BT->RootNode, MaxDepth, 0));
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SerializeNode — base serialization for any UBTNode
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetBehaviorTreeInfo::SerializeNode(UBTNode* Node) const
{
	if (!Node)
	{
		return MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	Obj->SetStringField(TEXT("node_name"), Node->NodeName.IsEmpty() ? Node->GetClass()->GetName() : Node->NodeName);
	Obj->SetStringField(TEXT("node_class"), Node->GetClass()->GetName());
	Obj->SetStringField(TEXT("description"), Node->GetStaticDescription());
	Obj->SetNumberField(TEXT("execution_index"), Node->GetExecutionIndex());
	Obj->SetNumberField(TEXT("depth"), Node->GetTreeDepth());

	return Obj;
}

//------------------------------------------------------------------------------
// SerializeCompositeNode — recursive serialization of composite + children
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetBehaviorTreeInfo::SerializeCompositeNode(
	UBTCompositeNode* CompositeNode, int32 MaxDepth, int32 CurrentDepth) const
{
	if (!CompositeNode)
	{
		return MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonObject> Obj = SerializeNode(CompositeNode);

	// Determine composite type from class
	FString CompositeType = TEXT("composite");
	if (CompositeNode->IsA<UBTComposite_Selector>())
	{
		CompositeType = TEXT("selector");
	}
	else if (CompositeNode->IsA<UBTComposite_Sequence>())
	{
		CompositeType = TEXT("sequence");
	}
	else if (CompositeNode->IsA<UBTComposite_SimpleParallel>())
	{
		CompositeType = TEXT("parallel");
	}
	Obj->SetStringField(TEXT("composite_type"), CompositeType);

	// Services attached to this composite
	if (CompositeNode->Services.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> ServicesArray;
		for (UBTService* Service : CompositeNode->Services)
		{
			if (Service)
			{
				ServicesArray.Add(MakeShared<FJsonValueObject>(SerializeNode(Service)));
			}
		}
		Obj->SetArrayField(TEXT("services"), ServicesArray);
	}

	// Children
	bool bShouldRecurse = (MaxDepth < 0 || CurrentDepth < MaxDepth);
	TArray<TSharedPtr<FJsonValue>> ChildrenArray;

	for (const FBTCompositeChild& Child : CompositeNode->Children)
	{
		TSharedPtr<FJsonObject> ChildObj = MakeShared<FJsonObject>();

		// Decorators on this child branch
		if (Child.Decorators.Num() > 0)
		{
			TArray<TSharedPtr<FJsonValue>> DecArray;
			for (UBTDecorator* Dec : Child.Decorators)
			{
				if (Dec)
				{
					DecArray.Add(MakeShared<FJsonValueObject>(SerializeNode(Dec)));
				}
			}
			ChildObj->SetArrayField(TEXT("decorators"), DecArray);
		}

		// The actual child node — either a composite (branch continues) or a task (leaf)
		if (Child.ChildComposite && bShouldRecurse)
		{
			ChildObj->SetObjectField(TEXT("node"),
				SerializeCompositeNode(Child.ChildComposite, MaxDepth, CurrentDepth + 1));
		}
		else if (Child.ChildComposite)
		{
			// Hit depth limit — serialize node info without recursing into children
			TSharedPtr<FJsonObject> ShallowNode = SerializeNode(Child.ChildComposite);
			ShallowNode->SetBoolField(TEXT("truncated"), true);
			ShallowNode->SetNumberField(TEXT("child_count"), Child.ChildComposite->GetChildrenNum());
			ChildObj->SetObjectField(TEXT("node"), ShallowNode);
		}
		else if (Child.ChildTask)
		{
			ChildObj->SetObjectField(TEXT("node"), SerializeNode(Child.ChildTask));
		}

		ChildrenArray.Add(MakeShared<FJsonValueObject>(ChildObj));
	}

	if (ChildrenArray.Num() > 0)
	{
		Obj->SetArrayField(TEXT("children"), ChildrenArray);
	}

	return Obj;
}


//------------------------------------------------------------------------------
// GetBlackboardInfo
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetBlackboardInfo::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	UBlackboardData* BBData = LoadObject<UBlackboardData>(nullptr, *AssetPath);
	if (!BBData)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Blackboard not found: %s"), *AssetPath));
	}

	TSharedPtr<FJsonObject> Result = SerializeBlackboardData(BBData);
	return FECACommandResult::Success(Result);
}
