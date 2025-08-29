// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Facades/MegaPlantPointFacade.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantFoliageFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "MegaPlantCarve.generated.h"

UENUM(BlueprintType)
enum class ECarveBasis : uint8
{
	LengthFromRoot UMETA(DisplayName = "Length from root"),
	FromBottom UMETA(DisplayName = "From Bottom"),
	ZPosition UMETA(DisplayName = "Z Position"),
	Radius UMETA(DisplayName = "Radius")
};

USTRUCT()
struct FMegaPlantCarveSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Carve")
	ECarveBasis CarveBasis = ECarveBasis::LengthFromRoot;

	UPROPERTY(EditAnywhere, Category="Carve", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float Carve = 0.0f;
};

struct FMegaPlantCarve
{
	static void ApplyCarve(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceCollection, const ECarveBasis CarveBasis,
	                       const float Carve);

private:
	static void UpdatePointScales(MegaPlants::Facades::FPointFacade& PointFacadeOut, const MegaPlants::Facades::FPointFacade& PointFacadeSource,
	                              const TArray<int>& BranchPoints, const float LastPointScale, const int32 LastPointIndex, const float CarveRatio,
	                              const int32 EndIndex, const float FirstPointTargetPScale);

	static void UpdateBranchLinkedIndices(MegaPlants::Facades::FBranchFacade& BranchFacadeOut, MegaPlants::Facades::FFoliageFacade& FoliageFacadeOut,
	                                      const TMap<int32, int32>& PointsOldIDsToNewIDs, const TArray<bool>& PointsRemoved,
	                                      const TMap<int32, int32>& FoliageInstancesOldIDsToNewIDs, const TArray<bool>& FoliageInstancesRemoved);

	static void RecomputeAttributes(MegaPlants::Facades::FPointFacade& PointFacadeOut, const MegaPlants::Facades::FPointFacade& PointFacadeSource,
	                                const MegaPlants::Facades::FBranchFacade& BranchFacade,
	                                const MegaPlants::Facades::FBranchFacade& BranchFacadeSource, const TMap<int32, int32>& BranchesNewIDsToOldIDs);

	static void CarveFromTop(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceCollection, const float Carve,
	                         const ECarveBasis CarveBasis);

	static void CarveFromBottom(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceCollection, const float Carve);

	static void ComputeMetadata(TMap<int32, int32>& OutBranchNumbersToBranchIDs, TMap<int32, float>& OutBranchNumbersToLengthFromRoots,
	                            const MegaPlants::Facades::FBranchFacade& BranchFacadeSource,
	                            const MegaPlants::Facades::FPointFacade& PointFacadeSource);

	static void RemoveEntriesAndRecomputeAttributes(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceCollection,
	                                                TArray<bool>& PointsToRemove, TArray<bool>& BranchesToRemove,
	                                                TArray<bool>& FoliageInstancesToRemove);
};
