// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/IKRetargetSettings.h"

#include "RetargetPoseOp.generated.h"

#define LOCTEXT_NAMESPACE "RetargetPoseOp"

UENUM()
enum class ERetargetPoseMode : uint8
{
	RetargetPose,
	AdditivePose,
};

USTRUCT(BlueprintType, meta = (DisplayName = "Retarget Pose Op Settings"))
struct IKRIG_API FIKRetargetPoseOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pose")
	ERetargetSourceOrTarget SourceOrTarget = ERetargetSourceOrTarget::Source;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pose")
	ERetargetPoseMode Mode = ERetargetPoseMode::RetargetPose;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pose")
	FName CurrentPose;
	
	virtual const UClass* GetControllerType() const override;
	
	virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Retarget Pose"))
struct IKRIG_API FIKRetargetPoseOp : public FIKRetargetOpBase
{
	GENERATED_BODY()
	
	virtual bool Initialize(
		const FIKRetargetProcessor& InProcessor,
		const FRetargetSkeleton& InSourceSkeleton,
		const FTargetSkeleton& InTargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& Log) override;
	
	virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	virtual FIKRetargetOpSettingsBase* GetSettings() override;

	virtual void SetSettings(const FIKRetargetOpSettingsBase* InSettings) override;
	
	virtual const UScriptStruct* GetSettingsType() const override;
	
	virtual const UScriptStruct* GetType() const override;

	UPROPERTY()
	FIKRetargetPoseOpSettings Settings;
};

/* The blueprint/python API for editing a Retarget Pose Op */
UCLASS(BlueprintType)
class IKRIG_API UIKRetargetPoseController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()
	
public:
	/* Get the current op settings as a struct.
	 * @return FIKRetargetPoseOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	FIKRetargetPoseOpSettings GetSettings();

	/* Set the op settings. Input is a custom struct type for this op.
	 * @param InSettings a FIKRetargetPoseOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	void SetSettings(FIKRetargetPoseOpSettings InSettings);
};

#undef LOCTEXT_NAMESPACE
