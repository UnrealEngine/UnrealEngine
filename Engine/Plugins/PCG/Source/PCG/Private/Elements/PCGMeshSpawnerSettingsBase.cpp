// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerSettingsBase.h"

#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerSettingsBase)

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
