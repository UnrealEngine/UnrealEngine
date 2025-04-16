// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataVisualizations/PCGBaseTextureDataVisualization.h"

#include "Data/PCGTextureData.h"

#include "AdvancedPreviewScene.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace PCGBaseTextureVisualizationConstants
{
	static const FSoftObjectPath PlaneMeshPath(TEXT("/Engine/BasicShapes/Plane.Plane"));
	static const FSoftObjectPath DebugMaterialPath(TEXT("Material'/PCG/DebugObjects/PCG_DebugMaterialTexture.PCG_DebugMaterialTexture'"));
}

TArray<TSharedPtr<FStreamableHandle>> FPCGBaseTextureDataVisualization::LoadRequiredResources(const UPCGData* Data) const
{
	TArray<TSharedPtr<FStreamableHandle>> LoadHandles;
	LoadHandles.Add(UAssetManager::GetStreamableManager().RequestAsyncLoad(PCGBaseTextureVisualizationConstants::PlaneMeshPath, nullptr));
	LoadHandles.Add(UAssetManager::GetStreamableManager().RequestAsyncLoad(PCGBaseTextureVisualizationConstants::DebugMaterialPath, nullptr));

	return LoadHandles;
}

FPCGSetupSceneFunc FPCGBaseTextureDataVisualization::GetViewportSetupFunc(const UPCGData* Data) const
{
	return [this, WeakData=TWeakObjectPtr<const UPCGBaseTextureData>(Cast<UPCGBaseTextureData>(Data))](FAdvancedPreviewScene* InScene, const TArray<UObject*>& InResources, FVector& OutViewLocation, float& OutOrbitDistance, TArray<TObjectPtr<UObject>>& OutManagedResources)
	{
		check(InScene);

		if (InResources.Num() != 2)
		{
			return;
		}

		if (!WeakData.IsValid())
		{
			UE_LOG(LogPCG, Error, TEXT("Failed to setup data viewport, the data was lost or invalid."));
			return;
		}

		if (WeakData->GetTextureResourceType() != EPCGTextureResourceType::TextureObject)
		{
			// @todo_pcg: Need to create a dynamic UTexture asset from an exported buffer handle in order to support EPCGTextureResourceType::ExportedTexture
			UE_LOG(LogPCG, Verbose, TEXT("Texture data uses an unsupported resource type for data viewport visualization."));
		}

		UMaterialInterface* DebugMaterial = Cast<UMaterialInterface>(InResources[1]);
		UMaterialInstanceDynamic* MaterialInstance = UMaterialInstanceDynamic::Create(DebugMaterial, GetTransientPackage());
		MaterialInstance->SetTextureParameterValue(FName(TEXT("DebugTexture")), WeakData->GetTexture());
		OutManagedResources.Add(MaterialInstance);

		TObjectPtr<UStaticMeshComponent> MeshComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		MeshComponent->SetStaticMesh(Cast<UStaticMesh>(InResources[0]));
		MeshComponent->OverrideMaterials.Add(MaterialInstance);
		OutManagedResources.Add(MeshComponent);

		if (GEditor->PreviewPlatform.GetEffectivePreviewFeatureLevel() <= ERHIFeatureLevel::ES3_1)
		{
			MeshComponent->SetMobility(EComponentMobility::Static);
		}

		static const FTransform MeshTransform(FRotator(0, 0, 90), FVector::ZeroVector, FVector::OneVector);
		InScene->AddComponent(MeshComponent, MeshTransform);

		// Bounds will be updated already by SetStaticMesh() call.
		const FBoxSphereBounds Bounds = MeshComponent->Bounds;
		InScene->SetFloorOffset(-Bounds.Origin.Z + Bounds.BoxExtent.Z);
		OutViewLocation = Bounds.Origin;

		if (Bounds.SphereRadius > 0.0f)
		{
			OutOrbitDistance = Bounds.SphereRadius * 2.0f;
		}
	};
}
