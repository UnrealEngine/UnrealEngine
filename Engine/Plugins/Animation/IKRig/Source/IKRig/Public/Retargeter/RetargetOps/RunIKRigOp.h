// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Retargeter/IKRetargetChainMapping.h"
#include "Retargeter/IKRetargetOps.h"
#include "Rig/IKRigProcessor.h"

#include "RunIKRigOp.generated.h"

#define LOCTEXT_NAMESPACE "RunIKRigOp"

USTRUCT(BlueprintType, meta = (DisplayName = "Solve IK Goal Settings"))
struct IKRIG_API FIKRetargetRunIKRigOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	/** The IK Rig asset to run when this op is executed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "IK Rig Asset", meta=(ReinitializeOnEdit))
	TObjectPtr<const UIKRigDefinition> IKRigAsset = nullptr;

	/** Goals in this list will be excluded from the rig */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "IK Rig Asset")
	TArray<FName> ExcludedGoals;
	
	// Draw IK goal locations. 
	UPROPERTY(EditAnywhere, Category = Debug)
	bool bDrawGoals = true;

	// Draw locations of the source bone (pre-solve)
	UPROPERTY(EditAnywhere, Category = Debug)
	bool bDrawGoalBoneLocations = true;

	// Adjust size of goal debug drawing in viewport
	UPROPERTY(EditAnywhere, Category = Debug)
	double GoalDrawSize = 5.0;
	
	// Adjust thickness of goal debug drawing in viewport
	UPROPERTY(EditAnywhere, Category = Debug)
	double GoalDrawThickness = 1.0;

	virtual const UClass* GetControllerType() const override;

	virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;
};

#if WITH_EDITOR
struct FRunIKRigOpGoalDebugData
{
	FName GoalName;
	FTransform InitialGoal;
	FTransform CurrentGoal;
};
#endif

USTRUCT(BlueprintType, meta = (DisplayName = "Run IK Rig"))
struct IKRIG_API FIKRetargetRunIKRigOp : public FIKRetargetOpBase
{
	GENERATED_BODY()
	
	virtual bool Initialize(
		const FIKRetargetProcessor& InProcessor,
		const FRetargetSkeleton& InSourceSkeleton,
		const FTargetSkeleton& InTargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& InLog) override;
	
	virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	virtual void OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp) override;

	virtual FIKRetargetOpSettingsBase* GetSettings() override;
	
	virtual const UScriptStruct* GetSettingsType() const override;

	virtual const UScriptStruct* GetType() const override;
	
	virtual bool CanHaveChildOps() const override { return true; };

	virtual const UIKRigDefinition* GetCustomTargetIKRig() const override;

	virtual FRetargetChainMapping* GetChainMapping() override;
	
	virtual void OnReinitPropertyEdited(const FPropertyChangedEvent* InPropertyChangedEvent) override;

	UPROPERTY()
	FIKRetargetRunIKRigOpSettings Settings;
	
	/* This op maintains its own chain mapping table to allow per-op mapping */
	UPROPERTY()
	FRetargetChainMapping ChainMapping;

#if WITH_EDITOR
	virtual void DebugDraw(
		FPrimitiveDrawInterface* InPDI,
		const FTransform& InComponentTransform,
		const double InComponentScale,
		const FIKRetargetDebugDrawState& InEditorState) const override;
	void SaveInitialGoalTransformsIntoDebugData(const FIKRetargetProcessor& InProcessor, const TArray<FTransform>& InTargetGlobalPose);
	void SaveCurrentGoalTransformsIntoDebugData();
	TArray<FRunIKRigOpGoalDebugData> GoalDebugData;
	static FCriticalSection DebugDataMutex;
#endif

	TArray<FName> GetRequiredTargetChains() const;
	
private:

	/** The IK Rig processor for running IK on the target */
	FIKRigProcessor IKRigProcessor;
};

/* The blueprint/python API for editing a Run IK Rig Op */
UCLASS(BlueprintType)
class IKRIG_API UIKRetargetRunIKRigController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()
	
public:
	/* Get the current op settings as a struct.
	 * @return FIKRetargetRunIKRigOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	FIKRetargetRunIKRigOpSettings GetSettings();

	/* Set the op settings. Input is a custom struct type for this op.
	 * @param InSettings a FIKRetargetRunIKRigOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	void SetSettings(FIKRetargetRunIKRigOpSettings InSettings);
};

#undef LOCTEXT_NAMESPACE
