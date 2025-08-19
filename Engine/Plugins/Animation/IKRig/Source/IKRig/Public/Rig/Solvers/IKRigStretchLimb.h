// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rig/IKRigDefinition.h"
#include "IKRigSolverBase.h"

#include "IKRigStretchLimb.generated.h"

struct FIKRigGoal;

#define UE_API IKRIG_API

UENUM(BlueprintType)
enum class EStretchLimbRotationMode : uint8
{
	None,
	OrientToGoal,
};

USTRUCT(BlueprintType)
struct FIKRigStretchLimbSettings : public FIKRigSolverSettingsBase
{
	GENERATED_BODY()

	/** The start bone assigned to this solver (usually the thigh or shoulder). */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Limb Setup")
	FName StartBone;

	/** The end bone assigned to this solver (usually the foot or ball). */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Limb Setup")
	FName EndBone;

	/** The end bone assigned to this solver (usually the foot or ball). */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Limb Setup")
	FName Goal;
	
	/** Determines whether to squash or stretch the bones to reach the goal. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Stretch Settings")
	bool bEnableStretching = true;

	/** The maximum distance the limb is allowed to stretch (beyond its rest length). Default is -1.0 (no limit).*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Stretch Settings")
	double MaximumStretchDistance = -1.0;

	/** The percentage of the bone chain length to straighten before stretching is applied (can prevent over extension).
	 * NOTE: At 1.0, the limb will not stretch until the goal is 100% of the length of the limb away from the root of the chain. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Stretch Settings", meta = (ClampMin = "0.1", ClampMax = "1.0", UIMin = "0.1", UIMax = "1.0"))
	double StretchStartPercent = 0.95;

	/** Determines how to affect the orientation of the bones in the chain. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rotation Settings")
	EStretchLimbRotationMode RotationMode = EStretchLimbRotationMode::OrientToGoal;

	/** Allow the end bone to be reoriented (0) or match the orientation of the goal (1). Range is 0-1. Default is 1.0. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rotation Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	double RotateEndBoneWithGoal = 1.0f;

	/** Number of FABRIK iterations to correct bones lengths. Adjust until the end bone converges on the goal. Default is 8. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Constraint Solving", meta = (UIMin = "0", UIMax = "50.0"))
	int32 Iterations = 8;

	/** The distance to squash the bones perpendicular to the pole vector when the limb is fully compressed.
	 * NOTE: tune this to help dense chains achieve a reasonable pose. Must be used with constraint iterations to fix bones lengths. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Constraint Solving", meta = (UIMin = "0", UIMax = "5000.0"))
	double SquashStrength = 50;
};

USTRUCT(BlueprintType)
struct FIKRigStretchLimbSolver : public FIKRigSolverBase
{
	GENERATED_BODY()
	
	// FIKRigSolverBase interface
	UE_API virtual void Initialize(const FIKRigSkeleton& InIKRigSkeleton) override;
	UE_API virtual void Solve(FIKRigSkeleton& InIKRigSkeleton, const FIKRigGoalContainer& InGoals) override;
	UE_API virtual void GetRequiredBones(TSet<FName>& OutRequiredBones) const override;
	UE_API virtual void GetRequiredGoals(TSet<FName>& OutRequiredGoals) const override;
	
	// solver settings
	UE_API virtual FIKRigSolverSettingsBase* GetSolverSettings() override;
	UE_API virtual const UScriptStruct* GetSolverSettingsType() const override;
	
	// goals
	UE_API virtual void AddGoal(const UIKRigEffectorGoal& InNewGoal) override;
	UE_API virtual void OnGoalRemoved(const FName& InGoalName) override;
	UE_API virtual void OnGoalRenamed(const FName& InOldName, const FName& InNewName) override;
	UE_API virtual void OnGoalMovedToDifferentBone(const FName& InGoalName, const FName& InNewBoneName) override;

	// goal settings
	virtual bool UsesCustomGoalSettings() const override { return false; };
	
	// start bone can be set on this solver
	virtual bool UsesStartBone() const override { return true; };
	virtual FName GetStartBone() const override { return Settings.StartBone; };
	UE_API virtual void SetStartBone(const FName& InRootBoneName) override;

#if WITH_EDITOR
	// return custom controller for scripting this solver
	virtual UIKRigSolverControllerBase* GetSolverController(UObject* Outer) override;
	// UI stuff
	virtual FText GetNiceName() const override;
	virtual bool GetWarningMessage(FText& OutWarningMessage) const override;
	virtual bool IsBoneAffectedBySolver(const FName& InBoneName, const FIKRigSkeleton& InIKRigSkeleton) const override;
#endif

	UPROPERTY()
	FIKRigStretchLimbSettings Settings;

private:

	void AimChainAtGoal(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation) const;

	void StoreBonePositions(FIKRigSkeleton& InIKRigSkeleton);
	void UpdateBoneOrientations(FIKRigSkeleton& InIKRigSkeleton);
	
	void SquashOrStretchChainParallel(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation) const;
	void SquashChainPerpendicular(FIKRigSkeleton& InIKRigSkeleton);
	void StretchChainFinal(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation) const;
	void ApplyParallelOffsetToChain(FIKRigSkeleton& InIKRigSkeleton, const FVector& ChainStart, const FVector& NewPoleVector, const FVector& CurrentPoleVector) const;

	void RunFABRIK(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation);
	void RunFABRIKBackwardPass(const FVector& Goal, TArray<FVector>& BonePositions);
	void RunFABRIKForwardPass(const FVector& Start, TArray<FVector>& BonePositions);

	void UpdateFKChildren(FIKRigSkeleton& InIKRigSkeleton);

	void RotateEndBoneWithGoal(FIKRigSkeleton& InIKRigSkeleton, const FIKRigGoal* Goal);
	
	double CalculateCurrentChainLength(FIKRigSkeleton& InIKRigSkeleton) const;
	
	void UpdateRestLengths(FIKRigSkeleton& InIKRigSkeleton);

	bool bIsInitialized = false;
	TArray<int32> BoneIndices;
	TArray<int32> ChildrenToUpdate;

	TArray<FVector> BonePositionsPreOffset;
	TArray<double> RestLengths;
	double TotalRestLength;
	TArray<double> PoleVectorParams;
	double InitialPoleVectorLenSq;
};


