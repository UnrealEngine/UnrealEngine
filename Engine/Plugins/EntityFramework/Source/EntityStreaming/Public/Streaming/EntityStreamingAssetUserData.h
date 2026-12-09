// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/AssetUserData.h"
#include "Streaming/EntityInitializer.h"
#include "EntityStreamingAssetUserData.generated.h"

struct FStreamingCellInstance;

/**
 * The streaming filter classes an entity lists in its streaming_component (see EntityStreamingFilters.h): the group
 * allows what any one of them allows. Sorted by class path and without duplicates, so equal groups compare equal.
 */
USTRUCT()
struct FEntityStreamingFilterGroup
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UClass>> Filters;

	bool operator==(const FEntityStreamingFilterGroup& InOther) const
	{
		return Filters == InOther.Filters;
	}
};

USTRUCT()
struct FEntityStreamingCell
{
	GENERATED_USTRUCT_BODY()

	/**
	 * The cell guid, which is the concatenation of all deterministic guids for top-level entities in this cell.
	 */
	UPROPERTY()
	FGuid Guid;

	/**
	 * The cell bounds, which is large enough to contain top-level entities in this cell.
	 */
	UPROPERTY()
	FBox Bounds;

	/**
	 * True if the cell should be spatially loaded or not.
	 */
	UPROPERTY()
	bool bIsSpatial = true;

	/**
	 * Streaming distance for this cell.
	 */
	UPROPERTY()
	double StreamingDistance = 0.0;

	/**
	 * The set of assets that needs to be loaded prior to load the cell.
	 */
	UPROPERTY()
	TArray<FTopLevelAssetPath> Assets;

	/**
	 * The set of assets that are not referenced by this cell, but used by child entities.
	 */
	UPROPERTY()
	TArray<int32> UnreferencedAssets;

	/** 
	 * Dependent cells can't be loaded until this cell is fully loaded.
	 * Also, this cell can't be unloaded until all dependent cells are unloaded.
	 */
	UPROPERTY()
	TArray<int32> Dependents;

	/**
	 * This node can't be loaded until all its prerequisite nodes are loaded.
	 */
	UPROPERTY()
	TArray<int32> Prerequisites;

	/**
	 * The streaming filters of the entities of this cell (see EntityStreamingFilters.h): one group per entity that
	 * lists filters, from the entities of the cell up to the root. The cell is only wanted while every group allows it,
	 * and a group allows what any of its filters allows. Empty for a cell that nothing filters.
	 */
	UPROPERTY()
	TArray<FEntityStreamingFilterGroup> Filters;
};

UCLASS()
class UEntityStreamingAssetUserData : public UAssetUserData
{
	GENERATED_UCLASS_BODY()

public:
	virtual TUniquePtr<IEntityInitializer> MakeEntityInitializer(const IEntityInitializer::FParams& InParams) const
	{
		return nullptr;
	}

	/**
	 * Populate loaded entities from a cooked cell package.
	 * Override in subclasses to customize entity discovery for different packing strategies.
	 * Called from the state machine on the game thread during the cooked runtime path.
	 *
	 * @param Cell           The streaming cell instance to populate LoadedEntities on.
	 * @param LoadedPackage  The loaded cooked package for this cell.
	 */
	virtual void PopulateLoadedEntities(FStreamingCellInstance& Cell, const UPackage* LoadedPackage) {}

	/** Returns true when any cell is transitioning between stable states. */
	inline bool IsActive() const
	{
		return NumTransitioningCells > 0;
	}

	/** Number of cells currently transitioning. Incremented/decremented in task and game threads. */
	std::atomic<int32> NumTransitioningCells = 0;

#if WITH_EDITOR
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& InCollector);

	struct FUncookedContext
	{
		struct FEntity
		{
			FName Package;
			FSoftObjectPath Path;
		};

		struct FCell
		{
			TArray<FEntity> Entities;
			TArray<FEntity> InnerEntities;
			TArray<FName> Packages;
			FLinkerInstancingContext* InstancingContext = nullptr;
		};

		struct FPackage
		{
			uint32 RefCount = 0;
			TObjectPtr<UPackage> Package;
			TArray<TObjectPtr<verse::entity>> Entities;
		};

		TMap<FGuid, FCell> CellEntityMap;
		TMap<FName, FPackage> LoadedPackagesMap;
	};

	TUniquePtr<FUncookedContext> UncookedContext;
#endif // WITH_EDITOR

	UPROPERTY()
	TArray<FEntityStreamingCell> StreamingCells;

	TUniquePtr<FLinkerInstancingContext> InstancingContext;
};
