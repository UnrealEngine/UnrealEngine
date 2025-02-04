// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Retargeter/IKRetargetOps.h"
#include "CurveRemapOp.generated.h"

#define LOCTEXT_NAMESPACE "CurveRemapOp"

USTRUCT(BlueprintType)
struct IKRIG_API FIKRetargetCurveRemapOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	// Add pairs of Source/Target curve names to remap. While retargeting, the animation from the source curves
	// will be redirected to the curves on the target skeletal meshes. Can be used to drive, blendshapes or other downstream systems.
	// NOTE: By default the IK Retargeter will automatically copy all equivalently named curves from the source to the
	// target. Remapping with this op is only necessary when the target curve name(s) are different.
	UPROPERTY(EditAnywhere, Category="OpSettings")
	TArray<FCurveRemapPair> CurvesToRemap;

	// This setting only applies to all curves when exporting retargeted animations.
	// True: all source curves are copied to the target animation sequence asset.
	// False: only remapped curves are left on the target animation sequence asset.
	UPROPERTY(EditAnywhere, Category="OpSettings")
	bool bCopyAllSourceCurves = true;
};

USTRUCT(BlueprintType)
struct IKRIG_API FIKRetargetCurveRemapOp : public FIKRetargetOpBase
{
	GENERATED_BODY()
	
	// NOTE: this op does not do anything in Initialize() or Run().
	// It implements GetCurvesToRetarget() which the retargeting anim node calls and manages
	// In the future we may remove this coupling and make the op itself do the work via callbacks
	virtual bool Initialize(
	const FIKRetargetProcessor& Processor,
		const FRetargetSkeleton& SourceSkeleton,
		const FTargetSkeleton& TargetSkeleton,
		FIKRigLogger& Log) override { bIsInitialized = true; return true; };
	virtual void Run(
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override {};

	virtual FIKRetargetOpSettingsBase* GetSettings() override
	{
		return &Settings;
	};
	
	virtual const UScriptStruct* GetSettingsType() const override
	{
		return FIKRetargetCurveRemapOpSettings::StaticStruct();
	}

	virtual void GetCurvesToRetarget(TArray<FCurveRemapPair>& OutCurvesToRetarget) override
	{
		OutCurvesToRetarget.Append(Settings.CurvesToRemap);
	};

	UPROPERTY()
	FIKRetargetCurveRemapOpSettings Settings;
	
#if WITH_EDITOR
	virtual FText GetNiceName() const override { return FText(LOCTEXT("RemapOpName", "Remap Curves")); };
	virtual FText GetWarningMessage() const override { return Message; };
	FText Message;
#endif
};

//
// BEGIN DEPRECATED UOBJECT-based OP
//

PRAGMA_DISABLE_DEPRECATION_WARNINGS

UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FIKRetargetCurveRemapOp.")
IKRIG_API UDEPRECATED_CurveRemapOp : public UDEPRECATED_RetargetOpBase
{
	GENERATED_BODY()
	
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct) override
	{
		OutInstancedStruct.InitializeAs(FIKRetargetCurveRemapOp::StaticStruct());
		FIKRetargetCurveRemapOp& NewOp = OutInstancedStruct.GetMutable<FIKRetargetCurveRemapOp>();
		NewOp.Settings.CurvesToRemap = CurvesToRemap;
		NewOp.Settings.bCopyAllSourceCurves = bCopyAllSourceCurves;
	};
	
	UPROPERTY()
	TArray<FCurveRemapPair> CurvesToRemap;
	UPROPERTY()
	bool bCopyAllSourceCurves = true;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
