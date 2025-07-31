// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rig/IKRigDefinition.h"
#include "IKRigSolverBase.h"

#include "IKRigStretchLimb.generated.h"

#define UE_API IKRIG_API

UENUM(BlueprintType)
enum class EStretchLimbTranslationType : uint8
{
	AllAxes,
	BoneLengthOnly,
};

UENUM(BlueprintType)
enum class EStretchLimbLengthType : uint8
{
	StraightLine,
	AlongBones,
};

UENUM(BlueprintType)
enum class EStretchLimbStretchMode : uint8
{
	None,
	SquashAndStretch,
	StretchOnly,
	SquashOnly,
};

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
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Translation Settings")
	EStretchLimbStretchMode StretchMode = EStretchLimbStretchMode::StretchOnly;

	/** Consider the length of the bone chain as either a straight line from start to end or the total length along the bones. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Translation Settings")
	EStretchLimbLengthType LengthType = EStretchLimbLengthType::AlongBones;
	
	/** Determines how to affect the translation of the bones in the chain. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Translation Settings")
	EStretchLimbTranslationType TranslationType = EStretchLimbTranslationType::BoneLengthOnly;

	/** Determines how to affect the orientation of the bones in the chain. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rotation Settings")
	EStretchLimbRotationMode RotationMode = EStretchLimbRotationMode::OrientToGoal;

	/** Allow the end bone to be reoriented (0) or match the orientation of the goal (1). Range is 0-1. Default is 1.0. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Global Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	double RotateEndBoneWithGoal = 0.0f;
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
	UE_API virtual bool UsesCustomGoalSettings() const override { return false; };
	
	// start bone can be set on this solver
	UE_API virtual bool UsesStartBone() const override { return true; };
	UE_API virtual FName GetStartBone() const override { return Settings.StartBone; };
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

	void OrientChain(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation) const;
	
	void TranslateChain(FIKRigSkeleton& InIKRigSkeleton, const FVector& GoalLocation) const;

	bool bIsInitialized = false;
	TArray<int32> BoneIndices;
	TArray<int32> ChildrenToUpdate;
};


