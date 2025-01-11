// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rig/IKRigDefinition.h"
#include "IKRigSolverBase.h"

#include "IKRigBodyMoverSolver.generated.h"

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigBodyMoverGoalSettings : public FIKRigGoalSettingsBase
{
	GENERATED_BODY()

	// The bone associated with this goal.
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Goal Settings")
	FName BoneName;

	// Scale the influence this goal has on the body. Range is 0-10. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Goal Settings", meta = (ClampMin = "0", ClampMax = "10", UIMin = "0.0", UIMax = "10.0"))
	float InfluenceMultiplier = 1.0f;
};

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigBodyMoverSettings : public FIKRigSolverSettingsBase
{
	GENERATED_BODY()

	// The target bone to move with the effectors.
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Body Mover Settings")
	FName StartBone;

	// Blend the translational effect of this solver on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionAlpha = 1.0f;

	// Multiply the POSITIVE X translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionPositiveX = 1.0f;

	// Multiply the NEGATIVE X translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionNegativeX = 1.0f;

	// Multiply the POSITIVE Y translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionPositiveY = 1.0f;

	// Multiply the NEGATIVE Y translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionNegativeY = 1.0f;

	// Multiply the POSITIVE Z translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionPositiveZ = 1.0f;

	//* Multiply the NEGATIVE Z translation. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float PositionNegativeZ = 1.0f;

	// Blend the total rotational effect on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float RotationAlpha = 1.0f;

	// Blend the X-axis rotational effect on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float RotateXAlpha = 1.0f;

	// Blend the Y-axis rotational effect on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float RotateYAlpha = 1.0f;

	// Blend the Z-axis rotational effect on/off. Range is 0-1. Default is 1.0.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Body Mover Settings", meta = (UIMin = "0.0", UIMax = "1.0"))
	float RotateZAlpha = 1.0f;
};

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigBodyMoverSolver : public FIKRigSolverBase
{
	GENERATED_BODY()
	
	UPROPERTY()
	FIKRigBodyMoverSettings Settings;
	
	UPROPERTY()
	TArray<FIKRigBodyMoverGoalSettings> AllGoalSettings;

	// FIKRigSolverBase interface
	virtual void Initialize(const FIKRigSkeleton& InIKRigSkeleton) override;
	virtual void Solve(FIKRigSkeleton& InIKRigSkeleton, const FIKRigGoalContainer& InGoals) override;
	virtual void GetRequiredBones(TSet<FName>& OutRequiredBones) const override;
	virtual void GetRequiredGoals(TSet<FName>& OutRequiredGoals) const override;

	// solver settings
	virtual FIKRigSolverSettingsBase* GetSolverSettings() override;
	virtual const UScriptStruct* GetSolverSettingsType() const override;
	
	// goals
	virtual void AddGoal(const UIKRigEffectorGoal& InNewGoal) override;
	virtual void OnGoalRemoved(const FName& InGoalName) override;
	virtual void OnGoalRenamed(const FName& InOldName, const FName& InNewName) override;
	virtual void OnGoalMovedToDifferentBone(const FName& InGoalName, const FName& InNewBoneName) override;

	// goal settings
	virtual bool UsesCustomGoalSettings() const override { return true; };
	virtual FIKRigGoalSettingsBase* GetGoalSettings(const FName& InGoalName) override;
	virtual const UScriptStruct* GetGoalSettingsType() const override;
	virtual void GetGoalsWithSettings(TSet<FName>& OutGoalsWithSettings) const override;
	
	// start bone can be set on this solver
	virtual bool UsesStartBone() const override { return true; };
	virtual FName GetStartBone() const override { return Settings.StartBone; };
	virtual void SetStartBone(const FName& InRootBoneName) override;

#if WITH_EDITOR
	// return custom controller for scripting this solver
	virtual UIKRigSolverControllerBase* GetSolverController(UObject* Outer) override;
	// UI stuff
	virtual FText GetNiceName() const override;
	virtual bool GetWarningMessage(FText& OutWarningMessage) const override;
	virtual bool IsBoneAffectedBySolver(const FName& InBoneName, const FIKRigSkeleton& InIKRigSkeleton) const override;
#endif

private:

	int32 GetIndexOfGoal(const FName& InGoalName) const;

	int32 BodyBoneIndex;
};

/* The blueprint/python API for modifying a Body Mover solver's settings in an IK Rig.
 * Can adjust Solver and Goal settings. */
UCLASS(BlueprintType)
class IKRIG_API UIKRigBodyMoverController : public UIKRigSolverControllerBase
{
	GENERATED_BODY()
	
public:

	/* Get the current solver settings as a struct.
	 * @return FIKRigBodyMoverSettings struct with the current settings used by the solver. */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	FIKRigBodyMoverSettings GetSolverSettings();

	/* Set the solver settings. Input is a custom struct type for this solver.
	 * @param InSettings a FIKRigBodyMoverSettings struct containing all the settings to apply to this solver */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	void SetSolverSettings(FIKRigBodyMoverSettings InSettings);

	/* Get the settings for the specified goal.
	 * @param InGoalName the name of the goal to get settings for
	 * @return FIKRigBodyMoverGoalSettings struct (empty if the specified goal does not belong to this solver) */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	FIKRigBodyMoverGoalSettings GetGoalSettings(const FName InGoalName);

	/* Set the settings for the specified goal.
	 * @param InGoalName: the name of the goal to assign the settings to.
	 * @param InSettings: a custom struct type with all the settings for a goal */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	void SetGoalSettings(const FName InGoalName, FIKRigBodyMoverGoalSettings InSettings);
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FBodyMoverGoalSettings.")
IKRIG_API UDEPRECATED_IKRig_BodyMoverEffector : public UObject
{
	GENERATED_BODY()

public:
	
	UPROPERTY()
	FName GoalName;
	UPROPERTY()
	FName BoneName;
	UPROPERTY()
	float InfluenceMultiplier = 1.0f;
};

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FBodyMoverSolver.")
IKRIG_API UDEPRECATED_IKRig_BodyMover : public UDEPRECATED_IKRigSolver
{
	GENERATED_BODY()
	
public:

	// upgrade patch to new UStruct-based solver
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct) override
	{
		OutInstancedStruct.InitializeAs(FIKRigBodyMoverSolver::StaticStruct());
		FIKRigBodyMoverSolver& NewSolver = OutInstancedStruct.GetMutable<FIKRigBodyMoverSolver>();

		// load solver settings
		NewSolver.SetEnabled(IsEnabled());
		NewSolver.Settings.StartBone = RootBone;
		NewSolver.Settings.PositionAlpha = PositionAlpha;
		NewSolver.Settings.PositionPositiveX = PositionPositiveX;
		NewSolver.Settings.PositionNegativeX = PositionNegativeX;
		NewSolver.Settings.PositionPositiveY = PositionPositiveY;
		NewSolver.Settings.PositionNegativeY = PositionNegativeY;
		NewSolver.Settings.PositionPositiveZ = PositionPositiveZ;
		NewSolver.Settings.PositionNegativeZ = PositionNegativeZ;
		NewSolver.Settings.RotationAlpha = RotationAlpha;
		NewSolver.Settings.RotateXAlpha = RotateXAlpha;
		NewSolver.Settings.RotateYAlpha = RotateYAlpha;
		NewSolver.Settings.RotateZAlpha = RotateZAlpha;
		// load goal settings
		for (const TObjectPtr<UDEPRECATED_IKRig_BodyMoverEffector>& Effector : Effectors_DEPRECATED)
		{
			FIKRigBodyMoverGoalSettings NewSettings;
			NewSettings.BoneName = Effector->BoneName;
			NewSettings.Goal = Effector->GoalName;
			NewSettings.InfluenceMultiplier = Effector->InfluenceMultiplier;
			NewSolver.AllGoalSettings.Add(NewSettings);
		}
	};
	
	UPROPERTY()
	FName RootBone;
	UPROPERTY()
	float PositionAlpha = 1.0f;
	UPROPERTY()
	float PositionPositiveX = 1.0f;
	UPROPERTY()
	float PositionNegativeX = 1.0f;
	UPROPERTY()
	float PositionPositiveY = 1.0f;
	UPROPERTY()
	float PositionNegativeY = 1.0f;
	UPROPERTY()
	float PositionPositiveZ = 1.0f;
	UPROPERTY()
	float PositionNegativeZ = 1.0f;
	UPROPERTY()
	float RotationAlpha = 1.0f;
	UPROPERTY()
	float RotateXAlpha = 1.0f;
	UPROPERTY()
	float RotateYAlpha = 1.0f;
	UPROPERTY()
	float RotateZAlpha = 1.0f;

	UE_DEPRECATED(5.6, "IK Rig refactored to not use UObjects")
	UPROPERTY(meta = (DeprecatedProperty))
	TArray<TObjectPtr<UDEPRECATED_IKRig_BodyMoverEffector>> Effectors_DEPRECATED;
	
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
