// Copyright Epic Games, Inc. All Rights Reserved.

#include "Units/Execution/RigUnit_RigModules.h"
#include "Units/RigUnitContext.h"
#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_RigModules)

FRigUnit_ResolveConnector_Execute()
{
	TArray<FRigElementKey> ResultArray;
	FRigUnit_ResolveArrayConnector::StaticExecute(ExecuteContext, Connector, SkipSocket, ResultArray, bIsConnected);
	if(ResultArray.IsEmpty())
	{
		Result = Connector;
	}
	else
	{
		Result = ResultArray[0];
	}
}

FRigUnit_ResolveArrayConnector_Execute()
{
	Result = {Connector};

	if (const URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		Result = Hierarchy->GetResolvedTargets(Connector);
		if(SkipSocket && !Result.IsEmpty())
		{
			for(FRigElementKey& ResultKey : Result)
			{
				if(ResultKey.Type == ERigElementType::Socket)
				{
					const FRigElementKey ParentOfSocket = Hierarchy->GetFirstParent(ResultKey);
					if(ParentOfSocket.IsValid())
					{
						ResultKey = ParentOfSocket;
					}
				}
			}
		}
	}

	bIsConnected = false;
	if(Result.Num() == 1)
	{
		bIsConnected = Result[0] != Connector;
	}
	else if(Result.Num() > 1)
	{
		bIsConnected = true;
	}
}

FRigUnit_GetCurrentNameSpace_Execute()
{
	if(!ExecuteContext.IsRigModule())
	{
#if WITH_EDITOR
		
		static const FString Message = TEXT("This node should only be used in a Rig Module."); 
		ExecuteContext.Report(EMessageSeverity::Warning, ExecuteContext.GetFunctionName(), ExecuteContext.GetInstructionIndex(), Message);
		
#endif
	}
	NameSpace = *ExecuteContext.GetRigModuleNameSpace();
}

FRigUnit_GetItemShortName_Execute()
{
	ShortName = NAME_None;

	if(const URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		ShortName = *Hierarchy->GetDisplayNameForUI(Item).ToString();
	}

	if(ShortName.IsNone())
	{
		ShortName = Item.Name;
	}
}

FRigUnit_GetItemNameSpace_Execute()
{
	NameSpace.Reset();
	HasNameSpace = false;

	if(const URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		const FString NameSpaceForItem = Hierarchy->GetNameSpace(Item);
		if(!NameSpaceForItem.IsEmpty())
		{
			NameSpace = NameSpaceForItem;
			HasNameSpace = true;
		}
	}
}

FRigUnit_IsItemInCurrentNameSpace_Execute()
{
	FString CurrentNameSpace;
	FRigUnit_GetCurrentNameSpace::StaticExecute(ExecuteContext, CurrentNameSpace);
	bool bHasNameSpace = false;
	FString ItemNameSpace;
	FRigUnit_GetItemNameSpace::StaticExecute(ExecuteContext, Item, bHasNameSpace, ItemNameSpace);

	Result = false;
	if(!CurrentNameSpace.IsEmpty() && !ItemNameSpace.IsEmpty())
	{
		Result = ItemNameSpace.Equals(CurrentNameSpace, ESearchCase::IgnoreCase); 
	}
}

FRigUnit_GetItemsInNameSpace_Execute()
{
	const URigHierarchy* Hierarchy = ExecuteContext.Hierarchy;
	if (!Hierarchy)
	{
		Items.Reset();
		return;
	}

	FString NameSpace;
	FRigUnit_GetCurrentNameSpace::StaticExecute(ExecuteContext, NameSpace);
	if(NameSpace.IsEmpty())
	{
		Items.Reset();
		return;
	}
	const FName NameSpaceName = *NameSpace;
	
	uint32 Hash = GetTypeHash(StaticStruct());
	Hash = HashCombine(Hash, GetTypeHash((int32)TypeToSearch));
	Hash = HashCombine(Hash, GetTypeHash(NameSpaceName));

	if(const FRigElementKeyCollection* Cache = Hierarchy->FindCachedCollection(Hash))
	{
		Items = Cache->Keys;
	}
	else
	{
		FRigElementKeyCollection Collection;
		Hierarchy->Traverse([Hierarchy, NameSpaceName, &Collection, TypeToSearch]
			(const FRigBaseElement* InElement, bool &bContinue)
			{
				bContinue = true;
						
				const FRigElementKey Key = InElement->GetKey();
				if(((uint8)TypeToSearch & (uint8)Key.Type) == (uint8)Key.Type)
				{
					const FName ItemNameSpace = Hierarchy->GetNameSpaceFName(Key);
					if(!ItemNameSpace.IsNone())
					{
						if(ItemNameSpace.IsEqual(NameSpaceName, ENameCase::IgnoreCase))
						{
							Collection.AddUnique(Key);
						}
					}
				}
			}
		);

		Hierarchy->AddCachedCollection(Hash, Collection);
		Items = Collection.Keys;
	}
}