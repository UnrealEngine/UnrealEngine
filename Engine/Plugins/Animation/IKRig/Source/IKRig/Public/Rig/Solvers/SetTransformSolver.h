// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rig/IKRigDefinition.h"
#include "IKRigSolverBase.h"

#include "SetTransformSolver.generated.h"

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigSetTransformSettings : public FIKRigSolverSettingsBase
{
	GENERATED_BODY()
	
	// The goal used to affect the bone transform
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Set Transform Settings")
	FName Goal;

	// The bone to affect
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Set Transform Settings")
	FName BoneToAffect;

	// Blend the translation on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Set Transform Effector", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float PositionAlpha = 1.0;

	// Blend the rotation on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Set Transform Effector", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float RotationAlpha = 1.0f;

	// Blend the total effect on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Set Transform Effector", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Alpha = 1.0f;

	// If true, the transform modification will propagate to the hierarchy below the target bone.
	UPROPERTY(EditAnywhere, Category = "Set Transform Settings")
	bool bPropagateToChildren = true;
};

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigSetTransform : public FIKRigSolverBase
{
	GENERATED_BODY()
	
	UPROPERTY()
	FIKRigSetTransformSettings Settings;

	// runtime
	virtual void Initialize(const FIKRigSkeleton& IKRigSkeleton) override;
	virtual void Solve(FIKRigSkeleton& InIKRigSkeleton, const FIKRigGoalContainer& InGoals) override;
	virtual void GetRequiredBones(TSet<FName>& OutRequiredBones) const override;
	virtual void GetRequiredGoals(TSet<FName>& OutRequiredGoals) const override;

	// settings
	virtual FIKRigSolverSettingsBase* GetSolverSettings() override;
	virtual const UScriptStruct* GetSolverSettingsType() const override;
	
	// goals
	virtual void AddGoal(const UIKRigEffectorGoal& InNewGoal) override;
	virtual void OnGoalRemoved(const FName& InGoalName) override;
	virtual void OnGoalRenamed(const FName& InOldName, const FName& InNewName) override;
	virtual void OnGoalMovedToDifferentBone(const FName& InGoalName, const FName& InNewBoneName) override;
	
#if WITH_EDITOR
	// return custom controller for scripting this solver
	virtual UIKRigSolverControllerBase* GetSolverController(UObject* Outer) override;
	// ui
	virtual FText GetNiceName() const override;
	virtual bool GetWarningMessage(FText& OutWarningMessage) const override;
	virtual bool IsBoneAffectedBySolver(const FName& InBoneName, const FIKRigSkeleton& InIKRigSkeleton) const override;
#endif

private:

	int32 BoneIndex = INDEX_NONE;
};

/* The blueprint/python API for modifying Set Transform settings in an IK Rig. */
UCLASS(BlueprintType)
class IKRIG_API UIKRigSetTransformController : public UIKRigSolverControllerBase
{
	GENERATED_BODY()
	
public:

	/* Get the current solver settings as a struct.
	 * @return FIKRigSetTransformSettings struct with the current settings used by the solver. */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	FIKRigSetTransformSettings GetSolverSettings();

	/* Set the solver settings. Input is a custom struct type for this solver.
	 * @param InSettings a FIKRigSetTransformSettings struct containing all the settings to apply to this solver */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	void SetSolverSettings(FIKRigSetTransformSettings InSettings);
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FSetTransformGoalSettings.")
IKRIG_API UDEPRECATED_IKRig_SetTransformEffector : public UObject
{
	GENERATED_BODY()

public:
	
	UPROPERTY()
	bool bEnablePosition = true;
	UPROPERTY()
	bool bEnableRotation = true;
	UPROPERTY()
	float Alpha = 1.0f;
};

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FSetTransform.")
IKRIG_API UDEPRECATED_IKRig_SetTransform : public UDEPRECATED_IKRigSolver
{
	GENERATED_BODY()

public:
	
	UDEPRECATED_IKRig_SetTransform()
	{
		Effector_DEPRECATED = CreateDefaultSubobject<UDEPRECATED_IKRig_SetTransformEffector>(TEXT("Effector"));
	}

	// upgrade patch to new UStruct-based solver
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct) override
	{
		OutInstancedStruct.InitializeAs(FIKRigSetTransform::StaticStruct());
		FIKRigSetTransform& NewSolver = OutInstancedStruct.GetMutable<FIKRigSetTransform>();
		NewSolver.SetEnabled(IsEnabled());
		NewSolver.Settings.Goal = Goal;
		NewSolver.Settings.BoneToAffect = RootBone;
		NewSolver.Settings.Alpha = Effector_DEPRECATED->Alpha;
		NewSolver.Settings.PositionAlpha = Effector_DEPRECATED->bEnablePosition ? 1.0f : 0.0f;
		NewSolver.Settings.RotationAlpha = Effector_DEPRECATED->bEnableRotation ? 1.0f : 0.0f;
	};

	UPROPERTY()
	FName Goal;
	UPROPERTY()
	FName RootBone;
	UPROPERTY(meta = (DeprecatedProperty))
	TObjectPtr<UDEPRECATED_IKRig_SetTransformEffector> Effector_DEPRECATED;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
