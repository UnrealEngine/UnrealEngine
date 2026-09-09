// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeMaterialOverrideAssetUserData.h"

#include "CompositeActor.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Layers/CompositeLayerPlate.h"
#include "Materials/MaterialInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CompositeMaterialOverrideAssetUserData)

namespace UE::Composite::Private
{
	static UObject* GetMaterialMeshAsset(const UMeshComponent& Mesh)
	{
		if (const UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(&Mesh))
		{
			return StaticMesh->GetStaticMesh();
		}
		if (const USkinnedMeshComponent* SkinnedMesh = Cast<USkinnedMeshComponent>(&Mesh))
		{
			return SkinnedMesh->GetSkinnedAsset();
		}
		return nullptr;
	}
}

bool UCompositeMaterialOverrideAssetUserData::MatchesPrimitive(const UPrimitiveComponent& Primitive) const
{
	if (OriginalMaterials.Num() != Primitive.GetNumMaterials())
	{
		return false;
	}
	if (const UMeshComponent* Mesh = Cast<UMeshComponent>(&Primitive))
	{
		// Asset identity is an additional guard for known asset-backed meshes, not a support requirement.
		return MeshAsset == UE::Composite::Private::GetMaterialMeshAsset(*Mesh)
			&& SlotNames == Mesh->GetMaterialSlotNames();
	}
	return true;
}

void UCompositeMaterialOverrideAssetUserData::ApplyMaterial(UPrimitiveComponent& Primitive, UMaterialInterface* Material)
{
	if (!IsValid(Material))
	{
		return;
	}

	Primitive.Modify();
	UMeshComponent* Mesh = Cast<UMeshComponent>(&Primitive);
	UCompositeMaterialOverrideAssetUserData* Data = Cast<UCompositeMaterialOverrideAssetUserData>(Primitive.GetAssetUserDataOfClass(StaticClass()));
	if (!Data && Primitive.GetNumMaterials() > 0)
	{
		Data = NewObject<UCompositeMaterialOverrideAssetUserData>(&Primitive, NAME_None, RF_Transactional);
		Data->Modify();
		if (Mesh)
		{
			Data->MeshAsset = UE::Composite::Private::GetMaterialMeshAsset(*Mesh);
			Data->SlotNames = Mesh->GetMaterialSlotNames();
		}
		Data->OriginalMaterials.SetNum(Primitive.GetNumMaterials());
		for (int32 Index = 0; Index < Data->OriginalMaterials.Num(); ++Index)
		{
			// Preserve inheritance for mesh overrides; other primitives expose their assignments through GetMaterial.
			Data->OriginalMaterials[Index] = Mesh
				? (Mesh->OverrideMaterials.IsValidIndex(Index) ? Mesh->OverrideMaterials[Index].Get() : nullptr)
				: Primitive.GetMaterial(Index);
		}
		Primitive.AddAssetUserData(Data);
	}

	// Subsequent applications, including custom composite materials, retain the pre-Composite snapshot.
	for (int32 Index = 0; Index < Primitive.GetNumMaterials(); ++Index)
	{
		Primitive.SetMaterial(Index, Material);
	}
}

void UCompositeMaterialOverrideAssetUserData::RestoreMaterials(UPrimitiveComponent& Primitive, const UCompositeLayerPlate* DepartingPlate)
{
	UCompositeMaterialOverrideAssetUserData* Data = Cast<UCompositeMaterialOverrideAssetUserData>(Primitive.GetAssetUserDataOfClass(StaticClass()));
	if (!Data || !Primitive.GetWorld())
	{
		return;
	}

	// Membership, not activation, owns the assignment. Inactive composites also need their materials.
	for (TActorIterator<ACompositeActor> It(Primitive.GetWorld()); It; ++It)
	{
		if (It->IsActorBeingDestroyed())
		{
			continue;
		}
		for (UCompositeLayerBase* Layer : It->GetCompositeLayers())
		{
			const UCompositeLayerPlate* Plate = Cast<UCompositeLayerPlate>(Layer);
			if (IsValid(Plate) && Plate != DepartingPlate && Plate->GetPrimitives().Contains(&Primitive))
			{
				return;
			}
		}
	}

	Primitive.Modify();
	if (Data->MatchesPrimitive(Primitive))
	{
		for (int32 Index = 0; Index < Data->OriginalMaterials.Num(); ++Index)
		{
			Primitive.SetMaterial(Index, Data->OriginalMaterials[Index]);
		}
		// Do not trim non-null out-of-range overrides added by a user after application.
		if (UMeshComponent* Mesh = Cast<UMeshComponent>(&Primitive);
			Mesh && !Mesh->OverrideMaterials.ContainsByPredicate([](const TObjectPtr<UMaterialInterface>& Material) { return Material != nullptr; }))
		{
			Mesh->EmptyOverrideMaterials();
		}
	}
	Primitive.RemoveUserDataOfClass(StaticClass());
}
