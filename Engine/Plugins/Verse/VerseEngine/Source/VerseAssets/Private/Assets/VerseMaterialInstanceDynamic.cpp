// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseMaterialInstanceDynamic.h"

#include "Assets/AssetTypes.h"
#include "AutoRTFM.h"
#include "VerseContentScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseMaterialInstanceDynamic)

void UVerseMaterialInstanceDynamic::Initialize(UMaterialInterface* ParentMaterial)
{
	if (ensure(!bIsInitialized))
	{
		InitializeMID(ParentMaterial);
		InitResources();
		bIsInitialized = true;
	}
}

void UVerseMaterialInstanceDynamic::OnAssignedAsOverride(const UObject* Owner)
{
	Super::OnAssignedAsOverride(Owner);

	OnAssigned.Broadcast(this, Owner);
}

void UVerseMaterialInstanceDynamic::OnRemovedAsOverride(const UObject* Owner)
{
	OnRemoved.Broadcast(this, Owner);

	Super::OnRemovedAsOverride(Owner);
}
