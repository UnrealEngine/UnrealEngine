// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Components/PrimitiveComponent.h"

#include "PVPlantDescription.generated.h"

USTRUCT()
struct FPVBranchDescription
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	int32 ParentBranchIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	int32 BranchIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	TArray<int32> ChildBranchIndices;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	TArray<int32> PointIndices;
};

USTRUCT()
struct FPVBranchHierarchyDescription
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	int32 RootBranchIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	TArray<FPVBranchDescription> Branches;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	TArray<FVector3f> Points;

	UPROPERTY(VisibleAnywhere, Category = "Branch Data")
	TArray<float> PointsRadii;

	int32 GetNumBranches() const
	{
		return Branches.Num();
	}

	int32 GetNumBranchPoints() const
	{
		return Points.Num();
	}

	enum class EValidateHierarchyResult
	{
		InvalidRootBranchIndex,
		InvalidRootBranchParentIndex,
		InvalidParentBranchIndex,
		InvalidBranchIndex,
		InvalidChildBranchIndex,
		InvalidPointIndex,
		BranchIndexMismatch,
		DisjointedHierarchy,
		CircularHierarchy,
		Success
	};
	EValidateHierarchyResult ValidateHierarchy() const;
};

USTRUCT()
struct FPVFoliagePointsDescription
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<FVector3f> Positions;

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<FQuat4f> Orientations;

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<FVector3f> Scales;

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<int32> FoliageIndices;
};

USTRUCT()
struct FPVFoliageDescription
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<FPVFoliagePointsDescription> FoliagePoints;

	UPROPERTY(VisibleAnywhere, Category = "Foliage Data")
	TArray<TObjectPtr<UStaticMesh>> FoliageMeshes;

	int32 GetNumFoliagePoints() const
	{
		int32 OutNumFoliagePoints = 0;
		for (const FPVFoliagePointsDescription& FoliagePointsDescription : FoliagePoints)
		{
			OutNumFoliagePoints += FoliagePointsDescription.Positions.Num();
		}
		return OutNumFoliagePoints;
	}
};

/*
* A Plant Description represents the minimal data required to extrapolate PV growth data from an existing plant
*/
USTRUCT()
struct FPVPlantDescription
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Plant Data")
	TArray<FPVBranchHierarchyDescription> BranchHierarchies;

	UPROPERTY(VisibleAnywhere, Category = "Plant Data")
	FPVFoliageDescription Foliage;

	int32 GetNumBranchPoints() const 
	{ 
		int32 NumPoints = 0;
		for (const FPVBranchHierarchyDescription& BranchHierarchy : BranchHierarchies)
		{
			NumPoints += BranchHierarchy.Points.Num();
		}
		return NumPoints; 
	}

	int32 GetNumBranches() const
	{
		int32 NumBranches = 0;
		for (const FPVBranchHierarchyDescription& BranchHierarchy : BranchHierarchies)
		{
			NumBranches += BranchHierarchy.Branches.Num();
		}
		return NumBranches;
	}

	int32 GetNumFoliagePoints() const { return Foliage.GetNumFoliagePoints(); }
};

// Internal, for debugging only
UCLASS(BlueprintType)
class PROCEDURALVEGETATIONEDITOR_API UPVPlantDescriptionDataAsset : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category = "Branch Hierarchy")
	FPVPlantDescription PlantDescription;
};

// Internal, for debugging only
UCLASS(Blueprintable, BlueprintType, meta = (BlueprintSpawnableComponent), MinimalAPI)
class UPVPlantDescriptionVisualizationComponent : public UPrimitiveComponent
{
	GENERATED_BODY()
public:

	UPROPERTY(EditAnywhere, Category = "Branch Hierarchy Asset")
	TObjectPtr<UPVPlantDescriptionDataAsset> PlantDescriptionDataAsset;

public:

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
};