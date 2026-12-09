// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Retargeter/RetargetOps/PinBoneOp.h"

#include "RelativePinTypes.generated.h"

UENUM(BlueprintType)
enum class EPinBoneScaleMode : uint8
{
	// Copy source scale
	CopySourceScale,
	// Fixed scale factor
	ApplyFixedScale,
};

USTRUCT(BlueprintType)
struct FPinBoneSettings
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Pinning", meta=(ReinitializeOnEdit))
	FBoneReference SourceBone;

	// The method used to calculate the translation of the pinned bone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning")
	EPinBoneTranslationMode TranslationMode = EPinBoneTranslationMode::CopyGlobalPosition;

	// The method used to calculate the rotation of the pinned bone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning")
	EPinBoneRotationMode RotationMode = EPinBoneRotationMode::CopyGlobalRotation;

	// The method used to calculate the scale of the pinned bone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning")
	EPinBoneScaleMode ScaleMode = EPinBoneScaleMode::CopySourceScale;

	// Default scale for prop attach bone (fixed mode, also init scale for scale solver)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning", meta=(ClampMin = "0.25", ClampMax = "4"))
	double AttachScale = 1.0;
	
	// Use static (underlying asset) base bounding box (otherwise component dynamic bounds)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Attach")
	bool bUseStaticBounds = true;
	
	// Apply intersection pushout to pin attach
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Attach")
	bool bIntersectPin = true;
	
	// Use physics asset instead of bounds for closest-point computations
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Attach")
	bool bUsePhysicsAssetClosestPoint = false;

	// Runtime overrideable component attachment 
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Attach") 
	TObjectPtr<USceneComponent> AttachedComponent;
	
	// Runtime overrideable property for force fixed props
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Attach")
	bool bPropIsForceFixed = false;
	
	// Runtime overrideable offset for props (be careful to use this setting, better combo with PropIsForceFixed checked.)
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Attach")
	FVector RuntimeOffsetAdjust = FVector::ZeroVector;
    	
	// Runtime overrideable weight (weight = 0 -> pin, weight = 1 -> relative ik)
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Attach", meta=(ClampMin = "0.0", ClampMax = "1"))
	double Weight = 1.0;
};

USTRUCT(BlueprintType)
struct FPinExtraBone
{
	GENERATED_BODY()
	
	// TODO: Could add local translation (might be useful for gliders)
	
	// Name of pin skeleton bone to add small constraint volume to
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning")
	FName BoneName;
	
	// Is this bone enabled (if found in pin-attached comp hierarchy)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning")
	bool bEnabled = true;
};


// Runtime pin data derived from FPinBoneSettings at initialize; shared by the relative ops.
struct FRelativePinBoneData
{
	EPinBoneTranslationMode TranslationMode;
	EPinBoneRotationMode RotationMode;
	EPinBoneScaleMode ScaleMode;

	// TODO: Do we still need bone?
	FName TargetBone;

	int32 SourceBoneIndex = INDEX_NONE;
	int32 TargetBoneIndex = INDEX_NONE;

	double AttachScale = 1.0;
	FTransform SourceTargetOffsetTfm = FTransform::Identity;
	FTransform SourceLocalRefTfm = FTransform::Identity;
	FTransform TargetLocalRefTfm = FTransform::Identity;
	FQuat RefRotDelta = FQuat::Identity;

	FVector RuntimeOffsetAdjust = FVector::ZeroVector;
	
	bool bIsForceFixed = false;
	bool bIntersectPin = false;
	bool bPhysAssetVolume = false;
	bool bUsingBounds = false;
};
