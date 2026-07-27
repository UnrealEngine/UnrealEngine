// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Retargeter/RetargetOps/PinBoneOp.h"

#include "RelativePinTypes.generated.h"

class UPhysicsAsset;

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
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning", meta=(ReinitializeOnEdit))
	EPinBoneTranslationMode TranslationMode = EPinBoneTranslationMode::CopyGlobalPosition;

	// The method used to calculate the rotation of the pinned bone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning", meta=(ReinitializeOnEdit))
	EPinBoneRotationMode RotationMode = EPinBoneRotationMode::CopyGlobalRotation;

	// The method used to calculate the scale of the pinned bone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning", meta=(ReinitializeOnEdit))
	EPinBoneScaleMode ScaleMode = EPinBoneScaleMode::CopySourceScale;

	// Default scale for prop attach bone (fixed mode, also init scale for scale solver)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pinning", meta=(ReinitializeOnEdit, ClampMin = "0.25", ClampMax = "4"))
	double AttachScale = 1.0;

	// TODO: Remove this or make it mesh component for 
	// Prop physics asset (can be set up at runtime)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> PropPhysicsAsset;
};


// Runtime pin data derived from FPinBoneSettings at initialize; shared by the relative ops.
struct FRelativePinBoneData
{
	EPinBoneTranslationMode TranslationMode;
	EPinBoneRotationMode RotationMode;
	EPinBoneScaleMode ScaleMode;

	// TODO: Do we still need bone?
	FName TargetBone;

	int32 SourceBoneIndex;
	int32 TargetBoneIndex;

	double AttachScale;
	FTransform SourceTargetOffsetTfm;
	FTransform SourceLocalRefTfm;
	FTransform TargetLocalRefTfm;
	FQuat RefRotDelta;

	// TODO: Ideally remove this and have data baked in if necessary
	TObjectPtr<UPhysicsAsset> PropPhysicsAsset;
};
