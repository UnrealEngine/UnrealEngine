// Copyright Epic Games, Inc. All Rights Reserved.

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

namespace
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

	// Growing is the expensive step of every preview, and TUniquePtr keeps each collection's address stable
	// across map growth because visualizer components hold raw pointers into these entries.
	TMap<FGrownCollectionKey, TUniquePtr<FManagedArrayCollection>> GrownCollectionCache;

	// What each visualizer was last handed. The component's own pointer cannot stand in for this: ClearCache
	// frees the collection, and the allocator can hand the same address back to the next grow.
	TMap<TWeakObjectPtr<UPVSkeletonVisualizerComponent>, const FManagedArrayCollection*> AppliedCollections;

	FGrownCollectionKey MakeGrownCollectionKey(const UProceduralVegetationGrowerPreset* Preset)
	{
		// FArchiveObjectCrc32 only reads the object, but its API takes a mutable pointer.
		FArchiveObjectCrc32 Checksum;
		return FGrownCollectionKey{ FSoftObjectPath(Preset), Checksum.Crc32(const_cast<UProceduralVegetationGrowerPreset*>(Preset)) };
	}

	const FManagedArrayCollection* GetOrGrowCollection(const UProceduralVegetationGrowerPreset* Preset)
	{
		const FGrownCollectionKey Key = MakeGrownCollectionKey(Preset);
		if (const TUniquePtr<FManagedArrayCollection>* Found = GrownCollectionCache.Find(Key))
		{
			return Found->Get();
		}

		TUniquePtr<FManagedArrayCollection> Grown = MakeUnique<FManagedArrayCollection>();
		FPVGrower::Grow(Preset->GrowthParams, *Grown, /*bUseSplitPoints*/true);

		return GrownCollectionCache.Add(Key, MoveTemp(Grown)).Get();
	}
}

void FPVGrowthPresetPreview::Regenerate(const UProceduralVegetationGrowerPreset* Preset, UPVSkeletonVisualizerComponent* VisualizerComponent, bool bUseMeshPreview)
{
	if (!Preset || !VisualizerComponent)
	{
		return;
	}

	const FManagedArrayCollection* Collection = GetOrGrowCollection(Preset);

	// SetCollection rebuilds the dynamic mesh and every point instance unconditionally, and a hovered
	// thumbnail re-renders every tick - only re-point the visualizer when the collection actually changed.
	const FManagedArrayCollection** Applied = AppliedCollections.Find(VisualizerComponent);
	if (Applied == nullptr || *Applied != Collection)
	{
		VisualizerComponent->SetCollection(Collection);
		AppliedCollections.Add(VisualizerComponent, Collection);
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
	GrownCollectionCache.Empty();
	AppliedCollections.Empty();
}
