// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintWorldChannelTrace.h"

#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LandscapeComponent.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "LandscapeNaniteComponent.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "MeshPaintChannelSet.h"
#include "ObjectCacheContext.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintWorldChannelTrace)

namespace UE::MeshPaintingToolset
{
	namespace WorldChannelTracePrivate
	{
		static constexpr int32 MaxTraces = 16;
		static constexpr double TraceLength = 1.0e7;

		/** A collision component stands for the render component that shows the surface. */
		static UPrimitiveComponent const* GetRenderComponent(UPrimitiveComponent const* InComponent)
		{
			if (ULandscapeHeightfieldCollisionComponent const* Collision = Cast<ULandscapeHeightfieldCollisionComponent>(InComponent))
			{
				if (ULandscapeComponent const* RenderComponent = Collision->GetRenderComponent())
				{
					return RenderComponent;
				}
			}
			return InComponent;
		}
	}

	UE::MeshPaintingCore::FMeshPaintWorldChannelMapping MakeWorldChannelMapping(FMeshPaintChannelDesc const& InDesc)
	{
		UE::MeshPaintingCore::FMeshPaintWorldChannelMapping Mapping;
		Mapping.UVToWorldScale = InDesc.UVToWorldScale;
		Mapping.WorldToUVBias = InDesc.WorldToUVBias;
		Mapping.ClampUVMin = InDesc.ClampUVMin;
		Mapping.ClampUVMax = InDesc.ClampUVMax;
		Mapping.bWriteRed = InDesc.bWriteRed;
		Mapping.bWriteGreen = InDesc.bWriteGreen;
		Mapping.bWriteBlue = InDesc.bWriteBlue;
		Mapping.bWriteAlpha = InDesc.bWriteAlpha;
		return Mapping;
	}

	bool IsTerrainComponent(UPrimitiveComponent const* InComponent)
	{
		if (InComponent == nullptr)
		{
			return false;
		}
		if (InComponent->IsA<ULandscapeComponent>() || InComponent->IsA<ULandscapeHeightfieldCollisionComponent>() || InComponent->IsA<ULandscapeNaniteComponent>())
		{
			return true;
		}
		// Found by path so mesh painting does not depend on the experimental plugin. Null while it is not loaded.
		UClass const* MeshTerrainClass = FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/MeshPartition"), TEXT("MeshPartitionStaticMeshComponent")));
		return MeshTerrainClass != nullptr && InComponent->IsA(MeshTerrainClass);
	}

	bool HasTerrainComponent(UWorld const* InWorld)
	{
		if (InWorld == nullptr)
		{
			return false;
		}
		TArray<UClass*, TInlineAllocator<4>> TerrainClasses = { ULandscapeComponent::StaticClass(), ULandscapeHeightfieldCollisionComponent::StaticClass(), ULandscapeNaniteComponent::StaticClass() };
		// Found by path so mesh painting does not depend on the experimental plugin. Null while it is not loaded.
		if (UClass* MeshTerrainClass = FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/MeshPartition"), TEXT("MeshPartitionStaticMeshComponent"))))
		{
			TerrainClasses.Add(MeshTerrainClass);
		}
		for (UClass* TerrainClass : TerrainClasses)
		{
			TArray<UObject*> Components;
			GetObjectsOfClass(TerrainClass, Components, true, RF_ClassDefaultObject | RF_ArchetypeObject, EInternalObjectFlags::Garbage);
			for (UObject const* Component : Components)
			{
				if (CastChecked<UActorComponent>(Component)->GetWorld() == InWorld)
				{
					return true;
				}
			}
		}
		return false;
	}

	FMeshPaintWorldChannelHitFilter::FMeshPaintWorldChannelHitFilter(UTexture const* InTexture, const EMeshPaintWorldChannelTraceFilter InFilter)
		: Texture(const_cast<UTexture*>(InTexture))
		, Filter(InFilter)
	{
	}

	void FMeshPaintWorldChannelHitFilter::GatherSamplingMaterials() const
	{
		if (bGatheredMaterials)
		{
			return;
		}
		bGatheredMaterials = true;
		UTexture* SampledTexture = Texture.Get();
		if (SampledTexture == nullptr)
		{
			return;
		}
		FObjectCacheContextScope ObjectCacheScope;
		for (UMaterialInterface* Material : ObjectCacheScope.GetContext().GetMaterialsAffectedByTexture(SampledTexture))
		{
			SamplingMaterials.Add(Material);
		}
	}

	bool FMeshPaintWorldChannelHitFilter::HasSamplingMaterials() const
	{
		GatherSamplingMaterials();
		return !SamplingMaterials.IsEmpty();
	}

	bool FMeshPaintWorldChannelHitFilter::DoesMaterialSampleTexture(UMaterialInterface const* InMaterial) const
	{
		if (bool const* Cached = MaterialResults.Find(InMaterial))
		{
			return *Cached;
		}

		GatherSamplingMaterials();

		// An instance samples what its parents sample, generated landscape instances included.
		bool bSamples = false;
		for (UMaterialInterface const* Material = InMaterial; Material != nullptr && !bSamples; )
		{
			bSamples = SamplingMaterials.Contains(Material);
			UMaterialInstance const* Instance = Cast<UMaterialInstance>(Material);
			Material = Instance != nullptr ? Instance->Parent.Get() : nullptr;
		}
		MaterialResults.Add(InMaterial, bSamples);
		return bSamples;
	}

	bool FMeshPaintWorldChannelHitFilter::Accepts(UPrimitiveComponent const* InComponent) const
	{
		if (InComponent == nullptr)
		{
			return false;
		}
		switch (Filter)
		{
		case EMeshPaintWorldChannelTraceFilter::Everything:
			return true;
		case EMeshPaintWorldChannelTraceFilter::TerrainOnly:
			return IsTerrainComponent(InComponent);
		case EMeshPaintWorldChannelTraceFilter::SelectedOnly:
		{
			AActor const* Owner = InComponent->GetOwner();
			return InComponent->IsSelectedInEditor() || (Owner != nullptr && Owner->IsSelectedInEditor());
		}
		case EMeshPaintWorldChannelTraceFilter::UsesChannelTexture:
		default:
			break;
		}

		TArray<UMaterialInterface*> Materials;
		WorldChannelTracePrivate::GetRenderComponent(InComponent)->GetUsedMaterials(Materials);
		for (UMaterialInterface const* Material : Materials)
		{
			if (Material != nullptr && DoesMaterialSampleTexture(Material))
			{
				return true;
			}
		}
		return false;
	}

	bool FMeshPaintWorldChannelHitFilter::FindHit(UWorld* InWorld, FRay const& InRay, FHitResult& OutHit) const
	{
		if (InWorld == nullptr)
		{
			return false;
		}

		FCollisionQueryParams Params(SCENE_QUERY_STAT(MeshPaintWorldChannelTrace), true);
		const FVector Start = InRay.Origin;
		const FVector End = InRay.Origin + InRay.Direction * WorldChannelTracePrivate::TraceLength;
		for (int32 TraceIndex = 0; TraceIndex < WorldChannelTracePrivate::MaxTraces; ++TraceIndex)
		{
			FHitResult Hit;
			if (!InWorld->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params))
			{
				return false;
			}
			UPrimitiveComponent const* Component = Hit.GetComponent();
			if (Accepts(Component))
			{
				OutHit = Hit;
				return true;
			}
			if (Component == nullptr)
			{
				return false;
			}
			Params.AddIgnoredComponent(Component);
		}
		return false;
	}
}
