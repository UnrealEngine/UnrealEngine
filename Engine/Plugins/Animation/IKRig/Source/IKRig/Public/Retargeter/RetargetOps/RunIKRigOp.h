// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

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
	UPROPERTY(EditAnywhere, Category = DebugDraw)
	bool bDrawGoals = true;

	// Draw locations of the source bone (pre-solve)
	UPROPERTY(EditAnywhere, Category = DebugDraw)
	bool bDrawGoalBoneLocations = true;

	// Adjust size of goal debug drawing in viewport
	UPROPERTY(EditAnywhere, Category = DebugDraw)
	double GoalDrawSize = 5.0;
	
	// Adjust thickness of goal debug drawing in viewport
	UPROPERTY(EditAnywhere, Category = DebugDraw)
	double GoalDrawThickness = 1.0;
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
		FIKRigLogger& InLog) override;
	
	virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	virtual FIKRetargetOpSettingsBase* GetSettings() override;
	
	virtual void SetSettings(const FIKRetargetOpSettingsBase* InSettings) override;
	
	virtual const UScriptStruct* GetSettingsType() const override;

	virtual const UScriptStruct* GetType() const override;

	virtual const UClass* GetControllerType() const override;
	
	virtual bool CanHaveChildOps() const override { return true; };

	UPROPERTY()
	FIKRetargetRunIKRigOpSettings Settings;

#if WITH_EDITOR
	virtual void RunInitialSetup(const UIKRetargeter* InRetargetAsset) override;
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
