// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationModifier.h"
#include "RelativePropsAnimModifier.h"
#include "UObject/ObjectPtr.h"

#include "RelativeGraphAnimModifier.generated.h"

class UPhysicsAsset;
class USkeletalMesh;

/**
 * Animation modifier for baking relative body (+ optional props) relationships directly into the unified graph-data anim notify (URelativeGraphBakeAnimNotify)
 */
UCLASS(meta = (IsBlueprintBase = true))
class URelativeGraphAnimModifier : public UAnimationModifier
{
	GENERATED_BODY()

public:
	/** Begin UAnimationModifier interface */
	RELATIVEBODYANIMUTILS_API virtual void OnApply_Implementation(UAnimSequence* InAnimation) override;
	RELATIVEBODYANIMUTILS_API virtual void OnRevert_Implementation(UAnimSequence* InAnimation) override;
	/** End UAnimationModifier interface */

public:
	/** Rate used to sample the animation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Units = "Hz", UIMin = 1))
	int SampleRate = 30;
	
	// TODO: Figure out quick-discard data write if we're going to keep this setting
	/** Threshold for determining if a bone pair can be considered to be having contact */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	float DistanceThreshold = 150.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TObjectPtr<USkeletalMesh> SkeletalMeshAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TObjectPtr<UPhysicsAsset> PhysicsAssetOverride;

	/** "Static" FK tracking bodies to be checked against effector bodies */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FName> TrackingBodyNames;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FName> EffectorBodyNames;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "SocketName"))
	TArray<FPropsInfo> PropsData;

	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bPropsFloorInfoBaking = false;

protected:
	/** Keep track of to be generated tracks during modifier application */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, meta = (Category = "Settings"))
	TSet<FName> GeneratedNotifyTracks;

	UPhysicsAsset* GetPhysicsAsset() const;
};
