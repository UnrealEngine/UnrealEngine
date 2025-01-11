// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rig/IKRigDefinition.h"
#include "IKRigSolverBase.h"

#include "Rig/Solvers/LimbSolver.h"

#include "IKRigLimbSolver.generated.h"


USTRUCT(BlueprintType)
struct IKRIG_API FIKRigLimbSolverSettings : public FLimbSolverSettings
{
	GENERATED_BODY()
	
	/** The first bone in the IK chain, for example the "hip" in a leg, or the "shoulder" in an arm */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, DisplayName = "Root Bone", Category = "Limb IK Settings")
	FName StartBone = NAME_None;

	/** The name of the IK goal to drive the end bone towards */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Limb IK Effector")
	FName GoalName = NAME_None;

	/** The name of the last bone in the IK chain. This is the bone you want to reach the goal. */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Limb IK Effector")
	FName EndBone = NAME_None;
};

USTRUCT(BlueprintType)
struct IKRIG_API FIKRigLimbSolver : public FIKRigSolverBase
{
	GENERATED_BODY()
	
	UPROPERTY()
	FIKRigLimbSolverSettings Settings;
	
	// runtime
	virtual void Initialize(const FIKRigSkeleton& InIKRigSkeleton) override;
	virtual void Solve(FIKRigSkeleton& InIKRigSkeleton, const FIKRigGoalContainer& InGoals) override;
	virtual void GetRequiredBones(TSet<FName>& OutRequiredBones) const override;
	virtual void GetRequiredGoals(TSet<FName>& OutRequiredGoals) const override;
	
	// solver settings
	virtual FIKRigSolverSettingsBase* GetSolverSettings() override;
	virtual const UScriptStruct* GetSolverSettingsType() const override;

	// goals
	virtual void AddGoal(const UIKRigEffectorGoal& InNewGoal) override;
	virtual void OnGoalRenamed(const FName& InOldName, const FName& InNewName) override;
	virtual void OnGoalMovedToDifferentBone(const FName& InGoalName, const FName& InNewBoneName) override;
	virtual void OnGoalRemoved(const FName& InGoalName) override;
	
	// start bone
	virtual bool UsesStartBone() const override;
	virtual void SetStartBone(const FName& InStartBoneName) override;
	virtual FName GetStartBone() const override;

#if WITH_EDITOR
	// return custom controller for scripting this solver
	virtual UIKRigSolverControllerBase* GetSolverController(UObject* Outer) override;
	
	// general UI
	virtual FText GetNiceName() const override;
	virtual bool GetWarningMessage(FText& OutWarningMessage) const override;
	virtual bool IsBoneAffectedBySolver(const FName& InBoneName, const FIKRigSkeleton& InIKRigSkeleton) const override;
#endif
	
private:

	static void GatherChildren(const int32 BoneIndex, const FIKRigSkeleton& InSkeleton, TArray<int32>& OutChildren);
	
	FLimbSolver Solver;
	TArray<int32> ChildrenToUpdate;
	
};

/* The blueprint/python API for modifying an Full-Body IK solver's settings in an IK Rig.
 * Can adjust Solver, Goal and Bone settings. */
UCLASS(BlueprintType)
class IKRIG_API UIKRigLimbSolverController : public UIKRigSolverControllerBase
{
	GENERATED_BODY()
	
public:

	/* Get the current solver settings as a struct.
	 * @return FIKRigLimbSolverSettings struct with the current settings used by the solver. */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	FIKRigLimbSolverSettings GetSolverSettings();

	/* Set the solver settings. Input is a custom struct type for this solver.
	 * @param InSettings a FIKRigLimbSolverSettings struct containing all the settings to apply to this solver */
	UFUNCTION(BlueprintCallable, Category = IKRig)
	void SetSolverSettings(FIKRigLimbSolverSettings InSettings);
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FIKRigLimbSolver.")
IKRIG_API UDEPRECATED_IKRig_LimbEffector : public UObject
{
	GENERATED_BODY()

public:
	UDEPRECATED_IKRig_LimbEffector() { SetFlags(RF_Transactional); }

	UPROPERTY()
	FName GoalName = NAME_None;
	UPROPERTY()
	FName BoneName = NAME_None;
};

UCLASS(Deprecated)
class UE_DEPRECATED(5.6, "This type has been replaced with FIKRigLimbSolver.")
IKRIG_API UDEPRECATED_IKRig_LimbSolver : public UDEPRECATED_IKRigSolver
{
	GENERATED_BODY()

public:

	UDEPRECATED_IKRig_LimbSolver()
	{
		Effector_DEPRECATED = CreateDefaultSubobject<UDEPRECATED_IKRig_LimbEffector>(TEXT("Effector"));
	}

	// upgrade patch to new UStruct-based solver
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct) override
	{
		OutInstancedStruct.InitializeAs(FIKRigLimbSolver::StaticStruct());
		FIKRigLimbSolver& NewSolver = OutInstancedStruct.GetMutable<FIKRigLimbSolver>();
		NewSolver.SetEnabled(IsEnabled());
		NewSolver.Settings.StartBone = RootName;
		NewSolver.Settings.GoalName = Effector_DEPRECATED->GoalName;
		NewSolver.Settings.EndBone = Effector_DEPRECATED->BoneName;
		NewSolver.Settings.ReachPrecision = ReachPrecision;
		NewSolver.Settings.HingeRotationAxis = HingeRotationAxis;
		NewSolver.Settings.MaxIterations = MaxIterations;
		NewSolver.Settings.bEnableLimit = bEnableLimit;
		NewSolver.Settings.MinRotationAngle = MinRotationAngle;
		NewSolver.Settings.bAveragePull = bAveragePull;
		NewSolver.Settings.PullDistribution = PullDistribution;
		NewSolver.Settings.ReachStepAlpha = ReachStepAlpha;
		NewSolver.Settings.bEnableTwistCorrection = bEnableTwistCorrection;
		NewSolver.Settings.EndBoneForwardAxis = EndBoneForwardAxis;
	}
	
	UPROPERTY()
	FName RootName = NAME_None;
	UPROPERTY()
	float ReachPrecision = 0.01f;
	UPROPERTY()
	TEnumAsByte<EAxis::Type> HingeRotationAxis = EAxis::None;
	UPROPERTY()
	int32 MaxIterations = 12;
	UPROPERTY()
	bool bEnableLimit = false;
	UPROPERTY()
	float MinRotationAngle = 15.f;
	UPROPERTY()
	bool bAveragePull = true;
	UPROPERTY()
	float PullDistribution = 0.5f;
	UPROPERTY()
	float ReachStepAlpha = 0.7f;
	UPROPERTY()
	bool bEnableTwistCorrection = false;
	UPROPERTY()
	TEnumAsByte<EAxis::Type> EndBoneForwardAxis = EAxis::Y;
	UPROPERTY(meta = (DeprecatedProperty))
	TObjectPtr<UDEPRECATED_IKRig_LimbEffector> Effector_DEPRECATED;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
