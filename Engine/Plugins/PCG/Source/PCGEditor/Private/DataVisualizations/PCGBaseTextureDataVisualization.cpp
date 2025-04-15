// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataVisualizations/PCGBaseTextureDataVisualization.h"

#include "Data/PCGTextureData.h"

#include "AdvancedPreviewScene.h"
#include "ProceduralMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace PCGBaseTextureVisualizationConstants
{
	static constexpr float DebugQuadSize = 500.0f;

	static const TArray<FVector> DebugMeshVertices =
	{
		FVector(-1, 0, -1) * DebugQuadSize,
		FVector( 1, 0, -1) * DebugQuadSize,
		FVector(-1, 0,  1) * DebugQuadSize,
		FVector( 1, 0,  1) * DebugQuadSize
	};

	static const TArray<int32> DebugMeshTriangles = { 0, 1, 2, 1, 3, 2 };

	static const TArray<FVector2D> DebugMeshUVs =
	{
		FVector2D(0, 0),
		FVector2D(1, 0),
		FVector2D(0, 1),
		FVector2D(1, 1)
	};

	static const FSoftObjectPath DebugMaterialPath(TEXT("Material'/PCG/DebugObjects/PCG_DebugMaterialTexture.PCG_DebugMaterialTexture'"));
}

TArray<TSharedPtr<FStreamableHandle>> FPCGBaseTextureDataVisualization::LoadRequiredResources(const UPCGData* Data) const
{
	return { UAssetManager::GetStreamableManager().RequestAsyncLoad(PCGBaseTextureVisualizationConstants::DebugMaterialPath, nullptr) };
}

FPCGSetupSceneFunc FPCGBaseTextureDataVisualization::GetViewportSetupFunc(const UPCGData* Data) const
{
	using namespace PCGBaseTextureVisualizationConstants;

	return [this, WeakData=TWeakObjectPtr<const UPCGBaseTextureData>(Cast<UPCGBaseTextureData>(Data))](FAdvancedPreviewScene* InScene, const TArray<UObject*>& InResources, FVector& OutViewLocation, float& OutOrbitDistance, TArray<TObjectPtr<UObject>>& OutManagedResources)
	{
		check(InScene);

		if (InResources.IsEmpty())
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

		UMaterialInterface* DebugMaterial = Cast<UMaterialInterface>(InResources[0]);
		UMaterialInstanceDynamic* MaterialInstance = UMaterialInstanceDynamic::Create(DebugMaterial, GetTransientPackage());
		MaterialInstance->SetTextureParameterValue(FName(TEXT("DebugTexture")), WeakData->GetTexture());
		OutManagedResources.Add(MaterialInstance);

		UProceduralMeshComponent* MeshComponent = NewObject<UProceduralMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		MeshComponent->CreateMeshSection(/*SectionIndex=*/0, DebugMeshVertices, DebugMeshTriangles, /*Normals=*/{}, DebugMeshUVs, /*UV1=*/{}, /*UV2=*/{}, /*UV3=*/{}, /*VertexColors=*/{}, /*Tangents=*/{}, /*bCreateCollision=*/false);
		MeshComponent->OverrideMaterials.Add(MaterialInstance);
		OutManagedResources.Add(MeshComponent);

		if (GEditor->PreviewPlatform.GetEffectivePreviewFeatureLevel() <= ERHIFeatureLevel::ES3_1)
		{
			MeshComponent->SetMobility(EComponentMobility::Static);
		}

		InScene->AddComponent(MeshComponent, FTransform::Identity);
		InScene->SetFloorOffset(DebugQuadSize * 2);

		OutViewLocation = FVector::ZeroVector;
		OutOrbitDistance = DebugQuadSize * 2;
	};
}
