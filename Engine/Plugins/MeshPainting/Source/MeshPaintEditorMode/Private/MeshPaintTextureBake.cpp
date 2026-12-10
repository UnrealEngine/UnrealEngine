// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTextureBake.h"

#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Engine/StaticMesh.h"
#include "ImageCore.h"
#include "Sampling/MeshMapBaker.h"
#include "Sampling/MeshPropertyMapEvaluator.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshLODResourcesToDynamicMesh.h"
#include "StaticMeshResources.h"
#include "VT/MeshPaintVirtualTexture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogMeshPaintModeHelpers, Log, All);

namespace UE::MeshPaintEditorMode
{
	void BakeVertexColorsToMeshPaintTexture(UMeshComponent* MeshComponent)
	{
		UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent);
		if (StaticMeshComponent == nullptr)
		{
			return;
		}

		UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
		if (StaticMesh == nullptr)
		{
			return;
		}

		const int32 LodIndex = 0;

		FStaticMeshRenderData const* RenderData = StaticMesh->GetRenderData();
		if (RenderData == nullptr || !RenderData->LODResources.IsValidIndex(LodIndex))
		{
			return;
		}

		// Convert() ensures on this, cooked meshes keep their vertex data on the CPU only when bAllowCPUAccess is set.
		if (!RenderData->LODResources[LodIndex].VertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess())
		{
			UE_LOGF(LogMeshPaintModeHelpers, Warning, "Can't import vertex colors to the mesh paint texture of %ls: LOD %d of static mesh %ls has no CPU accessible vertex data. Enable Allow CPU Access on the mesh.",
				*StaticMeshComponent->GetPathName(), LodIndex, *StaticMesh->GetPathName());
			return;
		}

		FStaticMeshComponentLODInfo* InstanceMeshLODInfo = StaticMeshComponent->LODData.IsValidIndex(LodIndex) ? &StaticMeshComponent->LODData[LodIndex] : nullptr;
		const bool bHasPerInstanceVertexColors = InstanceMeshLODInfo != nullptr && InstanceMeshLODInfo->OverrideVertexColors != nullptr;

		UE::Geometry::FStaticMeshLODResourcesToDynamicMesh::ConversionOptions ConversionOptions;
		ConversionOptions.bWantTangents = false;
		ConversionOptions.bWantMaterialIDs = false;

		UE::Geometry::FDynamicMesh3 DynamicMesh;
		UE::Geometry::FStaticMeshLODResourcesToDynamicMesh Converter;
		const bool bConverted = Converter.Convert(
			&RenderData->LODResources[LodIndex],
			ConversionOptions,
			DynamicMesh,
			bHasPerInstanceVertexColors,
			[InstanceMeshLODInfo](int32 Index)
			{
				return InstanceMeshLODInfo->OverrideVertexColors->VertexColor(Index);
			});

		// FMeshMapBaker checks the target UV layer, so a failed conversion must not reach it.
		// GetMeshPaintTextureCoordinateIndex() returns -1 for a mesh with no UV channels.
		const int32 UVLayer = StaticMeshComponent->GetMeshPaintTextureCoordinateIndex();
		if (!bConverted || !DynamicMesh.HasAttributes() || UVLayer < 0 || UVLayer >= DynamicMesh.Attributes()->NumUVLayers())
		{
			UE_LOGF(LogMeshPaintModeHelpers, Warning, "Can't import vertex colors to the mesh paint texture of %ls: LOD %d of static mesh %ls failed to convert or has no UV channel %d.",
				*StaticMeshComponent->GetPathName(), LodIndex, *StaticMesh->GetPathName(), UVLayer);
			return;
		}

		const int32 TextureSize = StaticMeshComponent->GetMeshPaintTextureResolution();

		const UE::Geometry::FDynamicMeshAABBTree3 DetailSpatial(&DynamicMesh);
		UE::Geometry::FMeshBakerDynamicMeshSampler DetailSampler(&DynamicMesh, &DetailSpatial);

		TSharedPtr<UE::Geometry::FMeshPropertyMapEvaluator, ESPMode::ThreadSafe> PropertyEval = MakeShared<UE::Geometry::FMeshPropertyMapEvaluator, ESPMode::ThreadSafe>();
		PropertyEval->Property = UE::Geometry::EMeshPropertyMapType::VertexColor;

		UE::Geometry::FMeshMapBaker Baker;
		Baker.SetTargetMesh(&DynamicMesh);
		Baker.SetDetailSampler(&DetailSampler);
		Baker.AddEvaluator(PropertyEval);
		Baker.SetTargetMeshUVLayer(UVLayer);
		Baker.SetDimensions(UE::Geometry::FImageDimensions(TextureSize, TextureSize));
		Baker.SetProjectionDistance(3.0f);
		Baker.SetSamplesPerPixel(1);
		Baker.SetFilter(UE::Geometry::FMeshMapBaker::EBakeFilterType::BSpline);
		Baker.SetGutterEnabled(true);
		Baker.SetGutterSize(4);
		Baker.Bake();

		FImageView ResultImage((FLinearColor*)Baker.GetBakeResults(0)[0]->GetImageBuffer().GetData(), TextureSize, TextureSize);
		FImage ConvertedImage;
		ResultImage.CopyTo(ConvertedImage, ERawImageFormat::BGRA8, EGammaSpace::sRGB);

		if (UTexture* ExistingAsset = StaticMeshComponent->MeshPaintTextureAsset)
		{
			// Update the MeshPaintTextureAsset.
			ExistingAsset->SetFlags(RF_Transactional);
			ExistingAsset->Modify();
			ExistingAsset->PreEditChange(nullptr);
			ExistingAsset->GetPartial<FTextureBuildData>().Source.Init(ConvertedImage);
			ExistingAsset->PostEditChange();
		}
		else
		{
			// Update the component owned texture.
			UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(StaticMeshComponent);
			NewTexture->GetPartial<FTextureBuildData>().Source.Init(ConvertedImage);
			NewTexture->UpdateResource();

			StaticMeshComponent->Modify();
			StaticMeshComponent->SetMeshPaintTexture(NewTexture);
		}
	}
}
