// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/PVGrowthPresetPreviewBuilder.h"

#include "Components/InstancedStaticMeshComponent.h"

#include "Containers/Map.h"

#include "DataAssets/ProceduralVegetationGrowerPreset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Implementations/PVGrower.h"

#include "Serialization/ArchiveObjectCrc32.h"

#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "Visualizations/PVSkeletonVisualizerComponent.h"

namespace PV::PresetBrowser::Internal
{
	// An edited preset must not serve the tree it grew before the edit, so a checksum of the preset's
	// parameters is part of the key - a changed parameter misses the cache and grows a fresh entry.
	struct FGrownCollectionKey
	{
		FSoftObjectPath PresetPath;
		uint32 ParamsChecksum = 0;

		bool operator==(const FGrownCollectionKey& Other) const
		{
			return PresetPath == Other.PresetPath && ParamsChecksum == Other.ParamsChecksum;
		}

		friend uint32 GetTypeHash(const FGrownCollectionKey& Key)
		{
			return HashCombine(GetTypeHash(Key.PresetPath), Key.ParamsChecksum);
		}
	};

	// Growing is the expensive step of a preview. Shared, so clearing this cache cannot drop a collection a live
	// preview is still using.
	TMap<FGrownCollectionKey, TSharedPtr<FManagedArrayCollection>> GrownCollectionCache;

	// What each visualizer was last handed. The component's own pointer cannot stand in for this: ClearCache
	// frees the collection, and the allocator can hand the same address back to the next grow.
	TMap<TWeakObjectPtr<UPVSkeletonVisualizerComponent>, const FManagedArrayCollection*> AppliedCollections;

	FGrownCollectionKey MakeGrownCollectionKey(const UProceduralVegetationGrowerPreset* Preset)
	{
		// FArchiveObjectCrc32 only reads the object, but its API takes a mutable pointer.
		FArchiveObjectCrc32 Checksum;
		return FGrownCollectionKey{ FSoftObjectPath(Preset), Checksum.Crc32(const_cast<UProceduralVegetationGrowerPreset*>(Preset)) };
	}

	TSharedPtr<const FManagedArrayCollection> GetOrGrowCollection(const UProceduralVegetationGrowerPreset* Preset)
	{
		const FGrownCollectionKey Key = MakeGrownCollectionKey(Preset);
		if (const TSharedPtr<FManagedArrayCollection>* Found = GrownCollectionCache.Find(Key))
		{
			return *Found;
		}

		TSharedPtr<FManagedArrayCollection> Grown = MakeShared<FManagedArrayCollection>();
		FPVGrower::Grow(Preset->GrowthParams, *Grown, /*bUseSplitPoints*/true);

		return GrownCollectionCache.Add(Key, MoveTemp(Grown));
	}
}

void FPVGrowthPresetPreview::Regenerate(const UProceduralVegetationGrowerPreset* Preset, UPVSkeletonVisualizerComponent* VisualizerComponent, bool bUseMeshPreview)
{
	if (!Preset || !VisualizerComponent)
	{
		return;
	}

	const TSharedPtr<const FManagedArrayCollection> Collection = PV::PresetBrowser::Internal::GetOrGrowCollection(Preset);

	// SetCollection rebuilds the dynamic mesh and every point instance unconditionally, and a hovered
	// thumbnail re-renders every tick - only re-point the visualizer when the collection actually changed.
	const FManagedArrayCollection** Applied = PV::PresetBrowser::Internal::AppliedCollections.Find(VisualizerComponent);
	if (Applied == nullptr || *Applied != Collection.Get())
	{
		VisualizerComponent->SetCollection(Collection);
		PV::PresetBrowser::Internal::AppliedCollections.Add(VisualizerComponent, Collection.Get());
	}

	// Only rebuilds when the mode actually flips, so this covers the collection-unchanged mode toggle.
	VisualizerComponent->SetUseMeshPreview(bUseMeshPreview);

	// RebuildSkeleton turns the point-sphere instances on whenever the mesh preview is active, but those
	// spheres are the skeleton-edit-tool affordance, not part of a plain mesh preview - keep them hidden.
	if (UInstancedStaticMeshComponent* PointInstancer = VisualizerComponent->GetPointMeshInstancerComponent())
	{
		PointInstancer->SetVisibility(false);
	}
}

void FPVGrowthPresetPreview::ClearCache()
{
	PV::PresetBrowser::Internal::GrownCollectionCache.Empty();
	PV::PresetBrowser::Internal::AppliedCollections.Empty();
}
