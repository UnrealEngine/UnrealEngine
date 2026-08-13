// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerSettingsBase.h"

#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerSettingsBase)

const FPCGMeshSelectorStructBase* UPCGMeshSpawnerSettingsBase::GetMeshSelector() const
{
	return MeshSelector.GetPtr<FPCGMeshSelectorStructBase>();
}

void UPCGMeshSpawnerSettingsBase::PostLoadMeshSelector()
{
	if (FPCGMeshSelectorStructBase* Selector = MeshSelector.GetMutablePtr<FPCGMeshSelectorStructBase>())
	{
		Selector->PostLoadFixup(this);
	}

	RefreshMeshSelectorState();
}

void UPCGMeshSpawnerSettingsBase::RefreshMeshSelectorState()
{
	if (FPCGMeshSelectorStructBase* Selector = MeshSelector.GetMutablePtr<FPCGMeshSelectorStructBase>())
	{
		// Descriptors have no type picker of their own, so newly added entries arrive unset and only get a type here.
		Selector->SetDescriptorTypes(GetMeshDescriptorWrapperStruct());

#if WITH_EDITOR
		Selector->RefreshDisplayNames();
#endif // WITH_EDITOR
	}
}

void UPCGMeshSpawnerSettingsBase::SetInstancePackerType(TSubclassOf<UPCGInstanceDataPackerBase> InInstancePackerType)
{
	if (!InstancePackerParameters || InInstancePackerType != InstancePackerType)
	{
		if (InInstancePackerType != InstancePackerType)
		{
			InstancePackerType = InInstancePackerType;
		}

		RefreshInstancePacker();
	}
}

void UPCGMeshSpawnerSettingsBase::RefreshInstancePacker()
{
	if (InstancePackerType)
	{
		ensure(IsInGameThread());

		if (InstancePackerParameters)
		{
#if WITH_EDITOR
			InstancePackerParameters->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
#endif
			InstancePackerParameters->MarkAsGarbage();
			InstancePackerParameters = nullptr;
		}

		const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects);
		InstancePackerParameters = NewObject<UPCGInstanceDataPackerBase>(this, InstancePackerType, NAME_None, Flags);
	}
	else
	{
		InstancePackerParameters = nullptr;
	}
}
