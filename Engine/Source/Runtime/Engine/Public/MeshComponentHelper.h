// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/Material.h"
#include "Materials/MaterialRelevance.h"
#include "Materials/MaterialInterface.h"
#include "MaterialDomain.h"
#include "RHIFeatureLevel.h"

/** Helper class used to share implementation for different MeshComponent types */
class FMeshComponentHelper
{
public:
	template<class T>
	static FMaterialRelevance GetMaterialRelevance(const T& Component, ERHIFeatureLevel::Type InFeatureLevel);

	template<class T>
	static void GetUsedRayTracingOnlyMaterials(const T& Component, TArray<UMaterialInterface*>& OutMaterials);
};

template<class T>
FMaterialRelevance FMeshComponentHelper::GetMaterialRelevance(const T& Component, ERHIFeatureLevel::Type InFeatureLevel)
{
	// Combine the material relevance for all materials.
	FMaterialRelevance Result;
	for (int32 ElementIndex = 0; ElementIndex < Component.GetNumMaterials(); ElementIndex++)
	{
		UMaterialInterface const* MaterialInterface = Component.GetMaterial(ElementIndex);
		if (!MaterialInterface)
		{
			MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
		}
		Result |= MaterialInterface->GetRelevance_Concurrent(InFeatureLevel);
	}

	TArray<TObjectPtr<UMaterialInterface>> AssetAndComponentMaterialSlotsOverlayMaterial;
	Component.GetMaterialSlotsOverlayMaterial(AssetAndComponentMaterialSlotsOverlayMaterial);
	bool bAllMaterialSlotOverride = true;
	for (const TObjectPtr<UMaterialInterface>& MaterialInterface : AssetAndComponentMaterialSlotsOverlayMaterial)
	{
		if (MaterialInterface)
		{
			Result |= MaterialInterface->GetRelevance_Concurrent(InFeatureLevel);
		}
		else
		{
			bAllMaterialSlotOverride = false;
		}
	}

	//If all material slot set an overlay material we wont use the global one
	if (!bAllMaterialSlotOverride)
	{
		UMaterialInterface const* OverlayMaterialInterface = Component.GetOverlayMaterial();
		if (OverlayMaterialInterface != nullptr)
		{
			Result |= OverlayMaterialInterface->GetRelevance_Concurrent(InFeatureLevel);
		}
	}

	return Result;
}

template<typename T>
void FMeshComponentHelper::GetUsedRayTracingOnlyMaterials(const T& Component, TArray<UMaterialInterface*>& OutMaterials)
{
	TArray<UMaterialInterface*> RayTracingMaterials;
	Component.GetStaticMesh()->GetUsedMaterials(RayTracingMaterials, [&Component](int32 MaterialIndex)
	{
		UMaterialInterface* OutMaterial = nullptr;

		// If we have a base materials array, use that
		if (Component.OverrideMaterials.IsValidIndex(MaterialIndex) && Component.OverrideMaterials[MaterialIndex])
		{
			OutMaterial = Component.OverrideMaterials[MaterialIndex];
		}
		// Otherwise get from static mesh
		else if (Component.GetStaticMesh())
		{
			OutMaterial = Component.GetStaticMesh()->GetMaterial(MaterialIndex);
		}

		if (OutMaterial)
		{
			//@note FH: temporary preemptive PostLoad until zenloader load ordering improvements
			OutMaterial->ConditionalPostLoad();

			if (UMaterialInterface* NaniteOverride = OutMaterial->GetNaniteOverride())
			{
				return OutMaterial;
			}
		}

		return (UMaterialInterface*)nullptr;
	});

	if (!RayTracingMaterials.IsEmpty())
	{
		RayTracingMaterials.RemoveAll([](UMaterialInterface* Material) { return Material == nullptr; });
		OutMaterials.Append(RayTracingMaterials);
	}
}