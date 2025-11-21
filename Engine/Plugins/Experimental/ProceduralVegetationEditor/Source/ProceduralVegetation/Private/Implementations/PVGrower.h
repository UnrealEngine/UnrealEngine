// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVGrowerParams.h"
#include "PVGrowerData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVGrower.generated.h"

struct FPVSeedPoint;
struct FPVPointGravityAttribute;

USTRUCT()
struct FPVGrower
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere , Category = "Grower" , meta=(UIMin=1.0f, UIMax=45.0f))
	uint32 GrowthCycles = 1;
	
	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVPhyllotaxyParams Phyllotaxy;

	UPROPERTY(EditAnywhere , Category = "Grower")
	bool bChildPhyllotaxySameAsParent = true;

	UPROPERTY(EditAnywhere , Category = "Grower")
	bool bLeafPhyllotaxySameAsChild = true;

	UPROPERTY(EditAnywhere , Category = "Grower" , meta = (EditCondition = "bChildPhyllotaxySameAsParent == false" , EditConditionHides))
	FPVPhyllotaxyParams PhyllotaxyChild;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVAxialParams AxialParams;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVLateralParams LateralParams;
	
	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVTrunkGrowthParams TrunkGrowth;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVBranchingParams Branching;

	UPROPERTY(EditAnywhere , Category = "Grower")
	bool bChildBranchingConditionSameAsParent = true;

	UPROPERTY(EditAnywhere , Category = "Grower" , meta = (EditCondition = "bChildBranchingConditionSameAsParent == false" , EditConditionHides))
	FPVBranchingParams BranchingChild;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVPhototropismParams Phototropism;

	UPROPERTY(EditAnywhere , Category = "Grower")
	bool bChildPhototropismSameAsParent = true;

	UPROPERTY(EditAnywhere , Category = "Grower" , meta = (EditCondition = "bChildPhototropismSameAsParent == false" , EditConditionHides))
	FPVPhototropismParams PhototropismChild;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVGrowerGravityParams GravityParams;

	UPROPERTY(EditAnywhere, Category = "Grower")
	FPVLeafGrowthParams LeafGrowth;

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVRandomAngleParams RandomAngle;

	UPROPERTY(EditAnywhere , Category = "Grower")
	bool bChildRandomAngleSameAsParent = true;

	UPROPERTY(EditAnywhere , Category = "Grower", meta = (EditCondition = "bChildRandomAngleSameAsParent == false" , EditConditionHides))
	FPVRandomAngleParams RandomAngleChild;

	UPROPERTY(/*EditAnywhere , Category = "Grower"*/)
	FPVAgeSenescenceSettings AgeSenescence;

	UPROPERTY()
	FPVGuideParams GuideSettings;

public:
	void Grow(const FPVSeedPoint& SeedPoint, FManagedArrayCollection& Collection) const;
	
	void FillCollection(FManagedArrayCollection& Collection, UPVGrowerData* Skeleton) const;

	float RandomValue(uint32 Seed) const;

	void InitializeGrowth(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const;

	void IterateGrowthCycles(UPVGrowerData* Skeleton) const;

	void PrintPoints(UPVGrowerData* Skeleton) const;

	void ConvertPointsToMeters(UPVGrowerData* Skeleton) const;
	
	void SplitBranchSourcePoints(UPVGrowerData* Skeleton) const;

	UPVGrowerPoint* InitializePointFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const;

	UPVGrowerPrimitive* InitializePrimitiveFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const;

	void ExecuteGrowthCycle(uint32 Cycle, UPVGrowerData* Skeleton) const;

	void CreateSprout(uint32 Cycle, UPVGrowerData* Skeleton) const;

	TArray<UPVGrowerPoint*> FindSproutCandidates(UPVGrowerData* Skeleton) const;

	TArray<UPVGrowerPoint*> FindSprouts(TArray<UPVGrowerPoint*> SproutCandidates, uint32 Cycle, UPVGrowerData* Skeleton) const;

	void SetNumberOfTriggered(TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton) const;
	
	uint32 GetPhyllotaxyMin(const FPVPhyllotaxyParams& InPhyllotaxy) const;

	uint32 GetPhyllotaxyMax(const FPVPhyllotaxyParams& InPhyllotaxy) const;

	void SetAxialElongation(TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton) const;

	void ApicalGrowthCycle(TArray<UPVGrowerPoint*> Sprouts, uint32 Cycle, UPVGrowerData* Skeleton) const;

	FVector SampleDirectionCone(const FVector& Direction, float AngleInRedians, float RandomX, float RandomY) const;

	void AxillaryGrowthCycle(TArray<UPVGrowerPoint*> Sprouts, uint32 Cycle, UPVGrowerData* Skeleton) const;

	void CodominantGrowth(UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton) const;

	void SetApicalDirectionForCodominantSprout(UPVGrowerPoint* Sprout) const;
	
	void CodominantSprouting(UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton) const;

	void PostGrowth(UPVGrowerData* Skeleton) const;
	
	void ApplyGravity(UPVGrowerData* Skeleton) const;
	
	void ApplyDavinciWeight(UPVGrowerData* Skeleton) const;
	
	void ApplyGravityWeight(UPVGrowerData* Skeleton) const;

	void AttributeAccumulation(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes) const;
	
	void RealignVectors(UPVGrowerData* Skeleton) const;
	
	void GravityBreakRoot(UPVGrowerData* Skeleton, TArray<int32>& BrokenPrimitives) const;

	void RemoveBrokenBranches(UPVGrowerData* Skeleton,const TArray<int32>& BrokenPrimitives) const;
	
	void RemoveBrokenPoints(UPVGrowerData* Skeleton) const;

	TArray<int32> FindNonBrokenBuds(UPVGrowerData* Skeleton, TArray<int32> PrimPoints) const;

	void ComputeGravity(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes) const;
	
	FQuat CreateGravityMatrix(const FPVPointGravityAttribute& Attribute) const;

	void RotateChildPoints(TArray<FPVPointGravityAttribute>& GravityAttributes, FPVPointGravityAttribute& Attribute,const FQuat& Quat) const;

	void UpdatePositions(UPVGrowerData* Skeleton,const TArray<FPVPointGravityAttribute>& GravityAttributes) const;
	
	void OnGrowthCycleEnd(UPVGrowerData* Skeleton) const;

private:

	void GetPhyllotaxy(FPVPhyllotaxyParams& OutPhyllotaxy, int Generation) const;

	void GetBranching(FPVBranchingParams& OutBranching, int Generation) const;
	
	void GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const;
	
	void GetRandomAngle(FPVRandomAngleParams& OutRandomAngle, int Generation) const;

private:

	UPROPERTY(EditAnywhere , Category = "Grower")
	uint32 RandomSeed = 0;
};
