// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVGrowerParams.h"
#include "PVGrowerData.h"
#include "PVLightDetection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Nodes/PVObjectInteractionSettings.h"
#include "PVGrower.generated.h"

struct FPVColliderMeshData;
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

	UPROPERTY(EditAnywhere , Category = "Grower")
	FPVAgeSenescenceSettings AgeSenescence;

	UPROPERTY()
	FPVGuideParams GuideSettings;

	UPROPERTY(EditAnywhere , Category = "Grower")
	TArray<FPVColliderParams> ColliderSettings; 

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

	void ExecuteGrowthCycle(uint32 Cycle, UPVGrowerData* Skeleton, FPVColliderMeshData& ColliderMeshData) const;
	
	void UpdateAge(UPVGrowerData* Skeleton) const;
	
	void DetectLight(UPVGrowerData* Skeleton) const;

	void DetectLight(UPVGrowerData* Skeleton, FPVColliderMeshData& ColliderMeshData) const;
	
	void ProcessPointLightData(UPVGrowerData* Skeleton, const TArray<FPVPointLightVectorData>& PointLightData) const;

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
	
	void BranchBreak(UPVGrowerData* Skeleton) const;

	void RemoveBuds(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Primitive, TArray<int32> BrokenBuds, TArray<UPVGrowerPrimitive*>& PrimitivesToRemove) const;

	void FindParentsToClean(UPVGrowerPrimitive* Primitive, TArray<int32>& CleanParents) const;

	void GetBranchesToRemoveForBrokenBud(UPVGrowerData* Skeleton, UPVGrowerPoint* Point, TArray<UPVGrowerPrimitive*>& RemoveBranches) const;

	void CleanParentsForBrokenBuds(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& RemoveBranches, TArray<int32>& CleanParents) const;

	void SetBrokenTip(UPVGrowerData* Skeleton, TArray<int32> UnbrokenPoints) const;

	TArray<int> ExtractBroken(const TArray<int32>& Points, const TArray<int32>& UnBrokenPoints) const;

	TArray<int32> FindNonBrokenBuds(UPVGrowerData* Skeleton, TArray<int32> PrimPoints) const;

	void FindAdopters(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& Adopters) const;
	
	void AdoptOrphans(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& Adopters) const;
	
	void RemoveLeftOverBranches(UPVGrowerData* Skeleton) const;

	void RemoveLeftOverPoints(UPVGrowerData* Skeleton) const;

	void CleanHierarchyForAdoption(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter,const TArray<UPVGrowerPrimitive*>& OrphanBranches) const;

	void AdoptOrphanPoints(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter, TArray<int32>& OrphanPoints) const;
	
	void ExtractOrphans(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter,const TArray<UPVGrowerPrimitive*>& Adopters, TArray<UPVGrowerPrimitive*>& OrphanBranches, TArray<int32>& OrphanPoints) const;

	void GroundHitBehaviour(UPVGrowerData* Skeleton) const;

	void RemovePrimitiveFromParent(UPVGrowerData* Skeleton, TObjectPtr<UPVGrowerPrimitive> Primitive) const;

	void DeactivateBrokenBuds(UPVGrowerData* Skeleton) const;

	TArray<UPVGrowerPrimitive*> GetGenerationalSortedPrimitives(UPVGrowerData* Skeleton) const;

	bool GetActiveInteractions(UPVGrowerData* Skeleton, UPVGrowerPoint* Point) const;

	void ComputeGravity(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes) const;
	
	FQuat CreateGravityMatrix(const FPVPointGravityAttribute& Attribute) const;

	void RotateChildPoints(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes, FPVPointGravityAttribute& Attribute,const FQuat& Quat) const;

	void UpdatePositions(UPVGrowerData* Skeleton,const TArray<FPVPointGravityAttribute>& GravityAttributes) const;
	
	void OnGrowthCycleEnd(UPVGrowerData* Skeleton) const;

private:

	void GetPhyllotaxy(FPVPhyllotaxyParams& OutPhyllotaxy, int Generation) const;
	
	float GetPhyllotaxyAngle(const FPVPhyllotaxyParams& InPhyllotaxy) const;

	void GetBranching(FPVBranchingParams& OutBranching, int Generation) const;
	
	void GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const;
	
	void GetRandomAngle(FPVRandomAngleParams& OutRandomAngle, int Generation) const;

	static float GetLengthFromTrunk(const UPVGrowerPoint* InPoint, float NextElongation);

private:

	UPROPERTY(EditAnywhere , Category = "Grower")
	uint32 RandomSeed = 0;
};
