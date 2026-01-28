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
struct FPVGrowerParams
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

	UPROPERTY(EditAnywhere , Category = "Light Senescence")
	FPVLightSenescenceSettings LightSenescence;

	UPROPERTY()
	FPVGuideParams GuideSettings;

	UPROPERTY(EditAnywhere , Category = "Grower")
	TArray<FPVColliderParams> ColliderSettings; 

	UPROPERTY(EditAnywhere , Category = "Grower")
	uint32 RandomSeed = 0;

	void GetPhyllotaxy(FPVPhyllotaxyParams& OutPhyllotaxy, int Generation) const;

	float GetPhyllotaxyAngle(const FPVPhyllotaxyParams& InPhyllotaxy) const;

	void GetBranching(FPVBranchingParams& OutBranching, int Generation) const;

	void GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const;

	void GetRandomAngle(FPVRandomAngleParams& OutRandomAngle, int Generation) const;
};

struct FPVGrower
{
	static void Grow(const FPVSeedPoint& SeedPoint, const FPVGrowerParams& InGrowerParams, FManagedArrayCollection& InCollection);
	
	static void Grow(const FManagedArrayCollection& InCollection, const FPVGrowerParams& InGrowerParams, FManagedArrayCollection& Collection);

	static void FillCollection(FManagedArrayCollection& Collection, UPVGrowerData* Skeleton);
	
	static void FillFromCollection(const FManagedArrayCollection& Collection, UPVGrowerData* Skeleton);
	
	static void FillPointsFromCollection(const FManagedArrayCollection& Collection, UPVGrowerData* Skeleton);
	
	static void FillBranchesFromCollection(const FManagedArrayCollection& Collection, UPVGrowerData* Skeleton);

	static float RandomValue(uint32 Seed);

	static void InitializeGrowth(const FPVGrowerParams& InGrowerParams, const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton);
	
	static void InitializeGrowth(const FManagedArrayCollection& InCollection, UPVGrowerData* Skeleton);

	static void IterateGrowthCycles(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton);

	static void PrintPoints(UPVGrowerData* Skeleton);

	static void ConvertPointsToCentimeters(UPVGrowerData* Skeleton);
	
	static void SplitBranchSourcePoints(UPVGrowerData* Skeleton);

	static UPVGrowerPoint* InitializePointFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton, const FPVGrowerParams& InGrowerParams);

	static UPVGrowerPrimitive* InitializePrimitiveFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton);

	static void ExecuteGrowthCycle(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton, const int InCycle, const FPVColliderMeshData& ColliderMeshData);
	
	static void UpdateAge(UPVGrowerData* Skeleton);
	
	static void DetectLight(UPVGrowerData* Skeleton, const FPVColliderMeshData& ColliderMeshData);
	
	static void ProcessPointLightData(UPVGrowerData* Skeleton, const TArray<FPVPointLightVectorData>& PointLightData);

	static void CreateSprout(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton, const int InCycle);

	static TArray<UPVGrowerPoint*> FindSproutCandidates(UPVGrowerData* Skeleton);

	static TArray<UPVGrowerPoint*> FindSprouts(const FPVGrowerParams& InGrowerParams, TArray<UPVGrowerPoint*> SproutCandidates, const int Cycle);

	static void SetNumberOfTriggered(TArray<UPVGrowerPoint*> Sprouts, const FPVGrowerParams& InGrowerParams);
	
	static uint32 GetPhyllotaxyMin(const FPVPhyllotaxyParams& InPhyllotaxy);

	static uint32 GetPhyllotaxyMax(const FPVPhyllotaxyParams& InPhyllotaxy);

	static void SetAxialElongation(TArray<UPVGrowerPoint*> Sprouts, const FPVAxialParams& InAxialParams, const int InRandomSeed);

	static void ApicalGrowthCycle(const FPVGrowerParams& InGrowerParams, TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton);

	static FVector SampleDirectionCone(const FVector& Direction, float AngleInRedians, float RandomX, float RandomY);

	static void AxillaryGrowthCycle(const FPVGrowerParams& InGrowerParams, TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton);

	static void CodominantGrowth(const FPVGrowerParams& InGrowerParams, UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton);

	static void SetApicalDirectionForCodominantSprout(const FPVGrowerParams& InGrowerParams, UPVGrowerPoint* Sprout);
	
	static void CodominantSprouting(const FPVGrowerParams& InGrowerParams, UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton);

	static void PostGrowth(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton);
	
	static void ApplyGravity(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton);
	
	static void ApplyDavinciWeight(UPVGrowerData* Skeleton, const FPVGrowerGravityParams& InGravityParams, const FPVLateralParams& InLateralParams);
	
	static void ApplyGravityWeight(UPVGrowerData* Skeleton, const FPVGrowerGravityParams& InGravityParams, const FPVLeafGrowthParams& InLeafGrowth, const FPVAxialParams& InAxialParams, const FPVAgeSenescenceSettings& InAgeSenescence);

	static void AttributeAccumulation(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes, const FPVGrowerGravityParams& InGravityParams, const FPVAxialParams& InAxialParams);
	
	static void RealignVectors(UPVGrowerData* Skeleton);
	
	static void GravityBreakRoot(UPVGrowerData* Skeleton, TArray<int32>& BrokenPrimitives, const FPVGrowerGravityParams& InGravityParams);

	static void RemoveBrokenBranches(UPVGrowerData* Skeleton,const TArray<int32>& BrokenPrimitives);
	
	static void BranchBreak(UPVGrowerData* Skeleton, const FPVAgeSenescenceSettings& InAgeSenescence, const FPVGrowerGravityParams& InGravityParams);

	static void RemoveBuds(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Primitive, TArray<int32> BrokenBuds, TArray<UPVGrowerPrimitive*>& PrimitivesToRemove);

	static void FindParentsToClean(UPVGrowerPrimitive* Primitive, TArray<int32>& CleanParents);

	static void GetBranchesToRemoveForBrokenBud(UPVGrowerData* Skeleton, UPVGrowerPoint* Point, TArray<UPVGrowerPrimitive*>& RemoveBranches);

	static void CleanParentsForBrokenBuds(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& RemoveBranches, TArray<int32>& CleanParents);

	static void SetBrokenTip(UPVGrowerData* Skeleton, TArray<int32> UnbrokenPoints, const FPVAgeSenescenceSettings& InAgeSenescence);

	static TArray<int> ExtractBroken(const TArray<int32>& Points, const TArray<int32>& UnBrokenPoints);

	static TArray<int32> FindNonBrokenBuds(UPVGrowerData* Skeleton, TArray<int32> PrimPoints, const FPVAgeSenescenceSettings& InAgeSenescence, const FPVGrowerGravityParams& InGravityParams);

	static void FindAdopters(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& Adopters);
	
	static void AdoptOrphans(UPVGrowerData* Skeleton, TArray<UPVGrowerPrimitive*>& Adopters);

	static void CleanHierarchyForAdoption(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter,const TArray<UPVGrowerPrimitive*>& OrphanBranches);

	static void AdoptOrphanPoints(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter, TArray<int32>& OrphanPoints);
	
	static void ExtractOrphans(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Adopter,const TArray<UPVGrowerPrimitive*>& Adopters, TArray<UPVGrowerPrimitive*>& OrphanBranches, TArray<int32>& OrphanPoints);

	static void GroundHitBehaviour(UPVGrowerData* Skeleton, const FPVGrowerGravityParams& InGravityParams);

	static void RemovePrimitiveFromParent(UPVGrowerData* Skeleton, TObjectPtr<UPVGrowerPrimitive> Primitive);

	static void DeactivateBrokenBuds(UPVGrowerData* Skeleton);

	static TArray<UPVGrowerPrimitive*> GetGenerationalSortedPrimitives(UPVGrowerData* Skeleton);

	static bool GetActiveInteractions(UPVGrowerData* Skeleton, UPVGrowerPoint* Point);

	static void ComputeGravity(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes, const FPVGrowerGravityParams& InGravityParams);
	
	static FQuat CreateGravityMatrix(const FPVPointGravityAttribute& Attribute, const FPVGrowerGravityParams& InGravityParams);

	static void RotateChildPoints(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes, FPVPointGravityAttribute& Attribute,const FQuat& Quat);

	static void UpdatePositions(UPVGrowerData* Skeleton,const TArray<FPVPointGravityAttribute>& GravityAttributes);
	
	static void OnGrowthCycleEnd(UPVGrowerData* Skeleton);

	static float GetLengthFromTrunk(const UPVGrowerPoint* InPoint, float NextElongation);

	static void AbscissionSenescence(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton, int32 Cycle);
	
	static bool LightSenescence(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton, FPVBud& Bud, UPVGrowerPrimitive* Primitive);

	static void DeActivateSenescenceChildren(UPVGrowerData* Skeleton, UPVGrowerPrimitive* Primitive);
	
	static void SetDegradationAmount(const FPVGrowerParams& InGrowerParams, UPVGrowerData* Skeleton, UPVGrowerPrimitive* Primitive, int32 Cycle);
	
	static void SetSenescence(UPVGrowerData* Skeleton, UPVGrowerPoint* Point, bool bDeactivate);
	
	static bool ApplyAgeSenescence(const FPVGrowerParams& InGrowerParams, UPVGrowerPoint* Point);
};
