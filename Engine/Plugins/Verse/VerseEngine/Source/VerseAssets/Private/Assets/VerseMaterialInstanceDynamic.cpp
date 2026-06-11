// Copyright Epic Games, Inc. All Rights Reserved.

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

void UVerseMaterialInstanceDynamic::BeginDestroy()
{
	Super::BeginDestroy();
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
