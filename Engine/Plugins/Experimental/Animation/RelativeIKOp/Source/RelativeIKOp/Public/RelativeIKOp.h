// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/IKRetargetSettings.h"
#include "RelativeIKOp.generated.h"

#define UE_API RELATIVEIKOP_API

#define LOCTEXT_NAMESPACE "RelativeIKOp"

struct FIKRigGoal;
struct FKShapeElem;
struct FResolvedBoneChain;
struct FAnimMontageInstance;
struct FIKRetargetRunIKRigOp;
class UPhysicsAsset;
class URelativeBodyBakeAnimNotify;

// Debug info for individual body pair contributions
struct FDebugRelativeTargetPairSpace
{
	FVector PairTarget;
	
	FVector PairRangeStart;
	FVector PairRangeEnd;
	
	FDoubleInterval FeasibleRange;
};

// Debug draw info for goal (with individual pair goal targets)
struct FDebugDrawTargetGoal
{
	FVector Goal;
	TArray<FVector> PairTargets;
};

// Debug draw info for source or target pair
struct FDebugDrawBodyPair
{
	FVector PosA_A;
	FVector PosB_B;
	
	bool bFullPos;
	FVector PosB_A;
	FVector PosA_B;
};

// Debug physics body info
struct FDebugDrawBodyInfo
{
	FName BodyName;
	FTransform BoneTfm;
};

// Used to hold all debug draw info for convenience
struct FDebugRelativeIKDrawInfo
{
	// Source/target vert pair info
	TArray<FDebugDrawBodyPair> SourcePairVerts;
	TArray<FDebugDrawBodyPair> TargetPairVerts;

	// Body info
	TArray<FDebugDrawBodyInfo> SourceBodyInfo;
	TArray<FDebugDrawBodyInfo> TargetBodyInfo;

	// Intersect info
	// TArray<FTransform> TargetIntersectTfms;
	TArray<TTuple<FVector,double>> TestSpheres;

	// Debug info for retarget pairs
	TArray<FDebugRelativeTargetPairSpace> PairRetargetInfo;
	// Final goal points with contributions
	TArray<FDebugDrawTargetGoal> TargetGoals;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Relative IK Settings"))
struct FIKRetargetRelativeIKOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	UE_API virtual const UClass* GetControllerType() const override;

	UE_API virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;

	// Source mesh physics asset for relative body pair tests 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Physics", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAssetOverride;

	// Target mesh physics asset for retargeting relative body pair vertices
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Physics", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> TargetPhysicsAssetOverride;

	// Physics body source -> target name mapping 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Source Target Mapping")
	TMap<FName,FName> BodyMapping;

	// Physics body names that should maintain relative spatial relationships with ContactBodies 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Pairs")
	TArray<FName> DomainBodies;

	// Physics body names that should be moved (IK goals) to maintain relative spatial relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Pairs", meta=(ReinitializeOnEdit))
	TArray<FName> ContactBodies;

	// Physics body names to do trivial intersection against Contact Bodies
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Pairs", meta=(ReinitializeOnEdit))
	TArray<FName> IntersectBodies;
	
	// Maximum distance for which body pair info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0.1"))
	double DistanceThreshold = 50.00;

	// Maximum distance for which body pair info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0"))
	double DistanceFade = 200.00;

	// Bias feasibility distance weighting relative to distance threshold (+ increase target feasibility/- reduced target feasibility)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	double FeasibilityLengthBias = 0.0;

	// IK Goal normalization (internally multiplied by total of contribution weights)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0", ClampMax = "1"))
	double ContributionSumWeight = 1.0;

	// Ignore source scaling when computing relative distance relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	bool bIgnoreSourceScale = true;

	// Alpha from contact-body to secondary body representation in contribution pairs
	UPROPERTY(BlueprintReadWrite, Category = "Parameters")
	double RetargetContactAlpha = 0.5;

	// Alpha between primary and secondary pair distance relationship
	UPROPERTY(BlueprintReadWrite, Category = "Parameters")
	double RetargetSpringAlpha = 0.5;

	// Enable debug displays
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bEnableDebugDraw = false;

	// Draw source and target body pair relationships for current animation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyPairs = false;

	// Draw full retarget space (quad) pair relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	TArray<FName> DebugFullRetargetPairBones;

	// Draw each pair's goal contribution (white) and show weighted final goal location (yellow)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawGoalContributions = false;

	// Draw retarget pair-line for each pair contribution 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawRetargetVertAverages = false;

	// Display source and target physics bodies for baked data
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawPhysicsBodies = false;

	// Display source and target physics bodies for baked data
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawIntersectionSpheres = false;

	// Run op and display debug info but DON'T update IK Goals
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDryRun = false;

	// Use distance to pair contact to blend towards direct contact
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestDistContactAlpha = true;

	// Dial back distance weighting based on feasibility length of target bone chain
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestFeasibilityWeight = true;

	// Move goals to avoid intersection with bodies in Intersect Bodies list
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestIntersectionFixup = true;

	// Use rotation-invariant space for physics body components on source/target
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestBodyRotInvariance = true;

	// Frames of temporal smoothing of body pair verts (0 is no smoothing)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features", meta=(ClampMin = "0", ClampMax = "7"))
	int32 TestTemporalSmoothingFrames = 3;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Relative IK Goal Op"))
struct FIKRetargetRelativeIKOp : public FIKRetargetOpBase
{
	GENERATED_BODY()
	
	UE_API virtual bool Initialize(
		const FIKRetargetProcessor& InProcessor,
		const FRetargetSkeleton& InSourceSkeleton,
		const FTargetSkeleton& InTargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& InLog) override;
	
	UE_API virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	UE_API virtual void AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent) override;

	UE_API virtual void OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp) override;

	UE_API virtual FIKRetargetOpSettingsBase* GetSettings() override;
	
	UE_API virtual const UScriptStruct* GetSettingsType() const override;
	
	UE_API virtual const UScriptStruct* GetType() const override;
	
	UE_API virtual const UScriptStruct* GetParentOpType() const override;

	UE_API virtual void OnParentReinitPropertyEdited(const FIKRetargetOpBase& InParentOp, const FPropertyChangedEvent* InPropertyChangedEvent) override;

	UPROPERTY()
	FIKRetargetRelativeIKOpSettings Settings;

private:
	void UpdateCacheBoneChains(const FIKRetargetProcessor& InProcessor, const FIKRetargetRunIKRigOp* ParentRigOp);
	void UpdateAllBoneMaps(FName SourceBoneName);
	void UpdateTargetBoneMap(FName TargetBoneName);
	void UpdateCacheSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton);
	void PreUpdateRelativeIKNotifyInfo();
	void UpdateCacheNotifyInfo(URelativeBodyBakeAnimNotify* NotifyInfo, float AnimStart, float AnimEnd);

	FName ApplyBodyMap(FName BodyName);
	void UpdateCacheChainInfo(const TArray<FTransform>& TargetPose, FName BoneName);
	void ComputeFeasibilityRange(FDoubleInterval& OutFeasibleRange, FName BoneName, FVector BoneChainOffset, FVector TargetRelativeToBoneV, FVector TargetRelativeToOpposeBoneV);
	// void FixupSphereIntersections();

	static double CalcLineSphereIntersect(const FVector& Center, double Radius, const FVector& StartPoint, const FVector& EndPoint);
	static double CalcIntersectionDelta(const FVector&  TargetPoint, double TargetRadius, const FTransform& ShapeTfm, FKShapeElem* ShapeElem, FVector& OutDeltaDir);
	
	static double CalcShapeSmallRadius(FKShapeElem* ShapeElem);
	static double CalcShapeAvgRadius(FKShapeElem* ShapeElem);

	static FTransform CalcReferenceShapeScale3D(FKShapeElem* ShapeElem);
	static FTransform GetBodyRotation(const UPhysicsAsset* PhysAsset, FName BoneName);
	static FTransform GetBodyTransformInvariant(const UPhysicsAsset* PhysAsset, FName BoneName);
	static FKShapeElem* FindBodyShape(const UPhysicsAsset* PhysAsset, FName BoneName);
	
	static double GetDistanceWeight(double Distance, double DistThreshold, double ScalarFade = 200.0);

#if WITH_EDITOR
public:
	UE_API virtual void DebugDraw(
		FPrimitiveDrawInterface* InPDI,
		const FTransform& InSourceTransform,
		const FTransform& InComponentTransform,
		const double InComponentScale,
		const FIKRetargetDebugDrawState& InEditorState) const override;

private:
	void DebugDrawBodyPairs(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugDrawBodyPair>& BodyPairs) const;
	void DebugDrawGoalContributions(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugDrawTargetGoal>& GoalInfoLis) const;
	void DebugDrawPairVertRetarget(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugRelativeTargetPairSpace>& RetargetPairList) const;
	void DebugDrawBodies(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, UPhysicsAsset* PhysAsset, const TArray<FDebugDrawBodyInfo>& PhysBodies) const;
	void DebugDrawPhysBody(FPrimitiveDrawInterface* InPDI, const FTransform& ParentTransform, double Scale, const FKShapeElem* ShapeElem, const FLinearColor& Color) const;
	
	void ResetDebugInfo();

	// Collection of all debug structures
	FDebugRelativeIKDrawInfo DebugDrawInfo;
	
	static UE_API FCriticalSection DebugDataMutex;
#endif
private:
	
	TObjectPtr<const UPhysicsAsset> SourcePhysicsAsset;
	TObjectPtr<const UPhysicsAsset> TargetPhysicsAsset;
	
	TObjectPtr<const UIKRigDefinition> TargetIKRig;

	// Cache notify-related data for faster weighted goal computations
	TObjectPtr<const URelativeBodyBakeAnimNotify> CachedNotifyInfo;
	float NotifyAnimStart;
	float NotifyAnimEnd;
	float SampleRate;

	// Cache source/target bone-names
	TArray<FName> SourceBoneNames;
	TArray<FName> TargetBoneNames;

	// Array of body-vert indices affecting each joint goal (for weighted averaging)
	TArray<TArray<int32>> CacheSourceBodyEffectVertIdx;
	TArray<FName> CacheSourceEffectBones;
	TArray<FName> CacheSourceDomainBones;
	TArray<double> FrameBoneWeights;
	TArray<FVector> FrameBoneTargets;

	// Cache skel and IK goal info
	// TMap<FName,FName> CacheIKBoneGoalMap;
	TMap<FName, const FResolvedBoneChain*> CacheBoneChains;
	TMap<FName,int32> CacheSourceSkelIndices;
	TMap<FName,int32> CacheTargetSkelIndices;
	// Additional per-frame ik cache maps for length lookup
	TMap<FName,double> CacheChainLengthMap;
	TMap<FName,FVector> CacheChainStartMap;
	
	FAnimMontageInstance* MontageInstance = nullptr;
};

/* The blueprint/python API for editing a Stride Warping Op */
UCLASS(MinimalAPI, BlueprintType)
class UIKRetargetRelativeIKController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()
	
public:

	/* Get the current op settings as a struct.
	 * @return FIKRetargetRelativeIKOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API FIKRetargetRelativeIKOpSettings GetSettings();

	/* Set the solver settings. Input is a custom struct type for this solver.
	 * @param InSettings a FIKRetargetRelativeIKOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API void SetSettings(FIKRetargetRelativeIKOpSettings InSettings);
};

#undef LOCTEXT_NAMESPACE

#undef UE_API
