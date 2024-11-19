// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowObject.h"

namespace UE::Dataflow::InstanceUtils
{
	static const FName DataflowAssetPropertyName("DataflowAsset");
	static const FName DataflowTerminalPropertyName("DataflowTerminal");

	bool HasValidDataflowAsset(UObject* Obj)
	{
		// first check if the object implements IDataflowGeneratedAssetInterface
		if (const IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(Obj))
		{
			return true;
		}
		// check if the class contains a dataflow asset and terminal node name properties
		if (UClass* Class = Obj->GetClass())
		{
			return Class->FindPropertyByName(DataflowAssetPropertyName) 
				&& Class->FindPropertyByName(DataflowTerminalPropertyName);
		}
		return false;

	}

	template<typename TDataflowType, typename TObjectType>
	TDataflowType* GetDataflowAssetFromObjectTemplate(TObjectType* Obj)
	{
		// first check if the object is itself the dataflow asset
		TDataflowType* DataflowObject = Cast<TDataflowType>(Obj);

		if (!DataflowObject)
		{
			// check if the object implements IDataflowGeneratedAssetInterface
			if (const IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(Obj))
			{
				DataflowObject = Interface->GetDataflowInstance().GetDataflowAsset();
			}
		}

		if (!DataflowObject && Obj)
		{
			// last search if the object has a property named DataflowAsset
			// @TODO(dataflow)  we should retire this code path eventually in favor of using the interface solution 
			if (const UClass* Class = Obj->GetClass())
			{
				if (FProperty* Property = Class->FindPropertyByName(DataflowAssetPropertyName))
				{
					DataflowObject = *Property->ContainerPtrToValuePtr<TDataflowType*>(Obj);
				}
			}
		}
		return DataflowObject;
	}

	UDataflow* GetDataflowAssetFromObject(UObject* Obj)
	{
		return GetDataflowAssetFromObjectTemplate<UDataflow, UObject>(Obj);
	}

	const UDataflow* GetDataflowAssetFromObject(const UObject* Obj)
	{
		return GetDataflowAssetFromObjectTemplate<const UDataflow, const UObject>(Obj);
	}

	FName GetTerminalNodeNameFromObject(UObject* Obj)
	{
		if (Obj)
		{
			// check if the object implements IDataflowGeneratedAssetInterface
			if (const IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(Obj))
			{
				return Interface->GetDataflowInstance().GetDataflowTerminal();
			}

			// last search if the object has a property named DataflowTerminal
			// @TODO(dataflow)  we should retire this code path eventually in favor of using the interface solution 
			if (UClass* Class = Obj->GetClass())
			{
				if (FProperty* Property = Class->FindPropertyByName(DataflowTerminalPropertyName))
				{
					return *Property->ContainerPtrToValuePtr<FName>(Obj);
				}
			}
		}
		return NAME_None;
	}

	TArray<FName> GetTerminalNodeNames(const UDataflow* DataflowAsset)
	{
		TArray<FName> TerminalNodeNames;
		if (DataflowAsset)
		{
			if (const TSharedPtr<UE::Dataflow::FGraph> DataflowGraph = DataflowAsset->Dataflow)
			{
				for (const TSharedPtr<FDataflowNode>& Node : DataflowGraph->GetNodes())
				{
					if (Node->AsType<FDataflowTerminalNode>())
					{
						TerminalNodeNames.Emplace(Node->GetName());
					}
				}
			}
		}
		return TerminalNodeNames;
	}
}

//---------------------------------------------------------------------------
// FDataflowInstance
//---------------------------------------------------------------------------

FDataflowInstance::FDataflowInstance(UObject* InOwner)
	: Owner(InOwner)
{
#if WITH_EDITOR
	// let listen to property change on the owner so we can listen to our own changes ( because we are a struct )
	if (Owner)
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.AddWeakLambda(Owner.Get(), [this](UObject* Obj, struct FPropertyChangedEvent& Event)
			{
				if (IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(Owner))
				{
					if (Obj == Interface->GetDataflowInstance().GetDataflowAsset())
					{
						OnOwnerPostEditChangeProperty(Event);
					}
				}
			});
	}
#endif
}

#if WITH_EDITOR
void FDataflowInstance::OnOwnerPostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();
	
	if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UDataflow, Variables))
	{
		// Add / remove / move properties / change type
		// resync variable from the dataflow asset
		SyncVariables();
	}
	else if (Variables.FindPropertyDescByName(MemberPropertyName))
	{
		// Specific variable change , nothing to sync 
		// nothing to do now ( potential may need to re-evaluate the dataflow )
		SyncVariables();
	}
}
#endif

FName FDataflowInstance::GetVariablePropertyName()
{
	return GET_MEMBER_NAME_CHECKED(FDataflowInstance, Variables);
}


void FDataflowInstance::SetDataflowAsset(UDataflow* InDataflowAsset)
{
	if (DataflowAsset != InDataflowAsset)
	{
		DataflowAsset = InDataflowAsset;
		SyncVariables();
	}
}

UDataflow* FDataflowInstance::GetDataflowAsset() const
{
	return DataflowAsset;
}

void FDataflowInstance::SetDataflowTerminal(FName TerminalNodeName)
{
	// todo(ccaillaud)  : in the future we should check that the terminal node is part of the assigned dataflow 
	DataflowTerminal = TerminalNodeName;
}

FName FDataflowInstance::GetDataflowTerminal() const
{
	return DataflowTerminal;
}

const FInstancedPropertyBag& FDataflowInstance::GetVariables() const
{
	return Variables;
}

const FInstancedPropertyBag& FDataflowInstance::GetVariables()
{
	return Variables;
}

FInstancedPropertyBag& FDataflowInstance::GetMutableVariables()
{
	return Variables;
}

bool FDataflowInstance::IsVariableOverridden(const FGuid PropertyID) const
{
	return OverriddenVariables.Contains(PropertyID);
}

void FDataflowInstance::SetVariableOverridden(const FGuid PropertyID, const bool bIsOverridden)
{
	if (bIsOverridden)
	{
		OverriddenVariables.AddUnique(PropertyID);
	}
	else
	{
		OverriddenVariables.Remove(PropertyID);
	}
	SyncVariables();
}

void FDataflowInstance::SyncVariables()
{
	if (DataflowAsset == nullptr)
	{
		Variables.Reset();
	}
	else
	{
		// In editor builds, sync with overrides.
		Variables.MigrateToNewBagInstanceWithOverrides(DataflowAsset->Variables, OverriddenVariables);

		// clean up differences
		RemoveOverridenVariablesNotInDataflowAsset();
	}
}

void FDataflowInstance::RemoveOverridenVariablesNotInDataflowAsset()
{
	// Remove overriden variables that do not exists in the dataflow asset
	if (!OverriddenVariables.IsEmpty())
	{
		if (const UPropertyBag* Bag = Variables.GetPropertyBagStruct())
		{
			for (TArray<FGuid>::TIterator It = OverriddenVariables.CreateIterator(); It; ++It)
			{
				if (!Bag->FindPropertyDescByID(*It))
				{
					It.RemoveCurrentSwap();
				}
			}
		}
		else
		{
			OverriddenVariables.Reset();
		}
	}
}
