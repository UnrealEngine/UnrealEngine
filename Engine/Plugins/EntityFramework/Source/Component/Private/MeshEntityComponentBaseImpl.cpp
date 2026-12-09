// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshEntityComponentBaseImpl.h"
#include "MeshEntityComponent.h"

//----------------------------------------------------------------------//
// FMeshEntityComponentBaseImpl
//----------------------------------------------------------------------//
FMeshEntityComponentBaseImpl::FMeshEntityComponentBaseImpl(verse::mesh_component& InOwner)
	: Owner(&InOwner)
{
}

FMeshEntityComponentBaseImpl::~FMeshEntityComponentBaseImpl() = default;

verse::mesh_component* FMeshEntityComponentBaseImpl::GetMeshComponent() const
{
	return Owner;
}

TNotNull<verse::mesh_component*> FMeshEntityComponentBaseImpl::GetMeshComponentChecked() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	checkf(MeshComponent, TEXT("Caller is expecting the mesh component to not be null"));
	return MeshComponent;
}

void FMeshEntityComponentBaseImpl::GetMaterialsFromComponent(TArray<TObjectPtr<verse::material>>& OutMaterials) const
{
	OutMaterials.Reset();
	if (verse::mesh_component* MeshComponent = GetMeshComponent())
	{
		OutMaterials = MeshComponent->GetSlotMaterials();
	}
}

void FMeshEntityComponentBaseImpl::GetMaterialsFromComponent(TArray<TObjectPtr<UMaterialInterface>>& OutMaterials) const
{
	if (verse::mesh_component* MeshComponent = GetMeshComponent())
	{
		MeshComponent->GetUEMaterials(OutMaterials);
	}
}

#if WITH_EDITOR
void FMeshEntityComponentBaseImpl::RemapOwnerMaterialCache(TConstArrayView<FName> OldMaterialSlotNames)
{
	GetMeshComponentChecked()->RemapMaterialCache(OldMaterialSlotNames);
}
#endif // WITH_EDITOR
