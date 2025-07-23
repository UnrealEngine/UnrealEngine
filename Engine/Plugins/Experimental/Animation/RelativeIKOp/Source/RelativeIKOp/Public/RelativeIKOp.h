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

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bEnableDebugDraw = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyPairs = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	TArray<FName> DrawTargetPairBones;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawGoalContributions = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawRetargetVertAverages = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyCoords = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawDomainBodies = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawContactBodies = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawIntersectTest = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestDistContactAlpha = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestFeasibilityWeight = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bTestIntersectionFixup = true;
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
	void UpdateBoneMaps(FName BoneName);
	void UpdateCacheSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton);
	void PreUpdateRelativeIKNotifyInfo();
	void UpdateCacheNotifyInfo(URelativeBodyBakeAnimNotify* NotifyInfo, float AnimStart, float AnimEnd);

	static double CalcLineSphereIntersect(const FVector& Center, double Radius, const FVector& StartPoint, const FVector& EndPoint);
	static double CalcIntersectionDelta(const FVector&  TargetPoint, double TargetRadius, const FTransform& ShapeTfm, FKShapeElem* ShapeElem, FVector& OutDeltaDir);
	
	static double CalcShapeSmallRadius(FKShapeElem* ShapeElem);
	static double CalcShapeAvgRadius(FKShapeElem* ShapeElem);

	static FTransform CalcReferenceShapeScale3D(FKShapeElem* ShapeElem);
	static FTransform GetBodyTransform(const UPhysicsAsset* PhysAsset, FName BoneName);
	static FKShapeElem* FindBodyShape(const UPhysicsAsset* PhysAsset, FName BoneName);
	static double GetDistanceWeight(double Distance, double DistThreshold, double ScalarFade = 200.0);

#if WITH_EDITOR
public:
	// TODO: Update DebugDraw API to provide source transform as well
	UE_API virtual void DebugDraw(
		FPrimitiveDrawInterface* InPDI,
		const FTransform& InSourceTransform,
		const FTransform& InComponentTransform,
		const double InComponentScale,
		const FIKRetargetDebugDrawState& InEditorState) const override;

	TArray<TTuple<FVector,FVector>> DebugDrawSourcePairVerts;
	TArray<TTuple<FVector,FVector>> DebugDrawTargetPairVerts;

	TArray<FTransform> DebugDrawSourceBodyTfms;
	TArray<FTransform> DebugDrawTargetBodyTfms;
	TArray<FTransform> DebugDrawIntersectTfms;
	TArray<TTuple<FVector,double>> DebugDrawTestSpheres;

	TArray<TTuple<FVector,FVector,FVector,FVector,FVector>> DebugDrawTargetContrib;
	TArray<TTuple<FVector,TArray<FVector>>> DebugDrawGoals;
	
	static UE_API FCriticalSection DebugDataMutex;
	// Add debug draw data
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
	TArray<TArray<int32>> CacheBodyEffectVertIdx;
	TArray<FName> CacheEffectBones;
	TArray<double> FrameBoneWeights;
	TArray<FVector> FrameBoneTargets;

	// Cache skel and IK goal info
	// TMap<FName,FName> CacheIKBoneGoalMap;
	TMap<FName, const FResolvedBoneChain*> CacheBoneChains;
	TMap<FName,int32> CacheSourceSkelIndices;
	TMap<FName,int32> CacheTargetSkelIndices;
	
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
