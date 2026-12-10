// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Engine/HitResult.h"
#include "Math/Ray.h"
#include "MeshPaintWorldChannel.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshPaintWorldChannelTrace.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class UMaterialInterface;
class UPrimitiveComponent;
class UTexture;
class UWorld;
struct FMeshPaintChannelDesc;

/** What the world channel brush can land on. Paint goes to every surface under it either way. */
UENUM()
enum class EMeshPaintWorldChannelTraceFilter : uint8
{
	/** Surfaces whose material samples the channel's texture. Misses materials that get it at runtime, through a parameter collection or a runtime virtual texture. */
	UsesChannelTexture,
	/** Landscape and mesh terrain. */
	TerrainOnly,
	/** Selected actors and components. */
	SelectedOnly,
	Everything,
};

namespace UE::MeshPaintingToolset
{
	UE_API UE::MeshPaintingCore::FMeshPaintWorldChannelMapping MakeWorldChannelMapping(FMeshPaintChannelDesc const& InDesc);

	/** Landscape (render, Nanite and collision components) or mesh terrain (MeshPartition static mesh components, found by class path). */
	UE_API bool IsTerrainComponent(UPrimitiveComponent const* InComponent);

	/** True when the world holds a component IsTerrainComponent accepts. Walks the object hash of those classes, so not for every frame. */
	UE_API bool HasTerrainComponent(UWorld const* InWorld);

	/** Decides which hits the world channel brush accepts. Results are cached per material for the life of the filter. */
	class FMeshPaintWorldChannelHitFilter
	{
	public:
		UE_API FMeshPaintWorldChannelHitFilter(UTexture const* InTexture, const EMeshPaintWorldChannelTraceFilter InFilter);

		UE_API bool Accepts(UPrimitiveComponent const* InComponent) const;

		/** First hit along the ray that Accepts. Rejected components are ignored and the ray traced again, up to 16 times. */
		UE_API bool FindHit(UWorld* InWorld, FRay const& InRay, FHitResult& OutHit) const;

		/** True when a loaded material samples the texture. Without one, Uses Channel Texture can't accept any hit. */
		UE_API bool HasSamplingMaterials() const;

	private:
		void GatherSamplingMaterials() const;
		bool DoesMaterialSampleTexture(UMaterialInterface const* InMaterial) const;

		TWeakObjectPtr<UTexture> Texture;
		EMeshPaintWorldChannelTraceFilter Filter = EMeshPaintWorldChannelTraceFilter::UsesChannelTexture;
		mutable bool bGatheredMaterials = false;
		/** Materials that sample the texture, as the object cache knows them. */
		mutable TSet<TObjectKey<UMaterialInterface>> SamplingMaterials;
		mutable TMap<TObjectKey<UMaterialInterface>, bool> MaterialResults;
	};
}

#undef UE_API
