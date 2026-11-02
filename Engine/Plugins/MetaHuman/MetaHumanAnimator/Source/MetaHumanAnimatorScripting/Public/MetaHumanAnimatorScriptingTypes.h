// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "Math/Vector2D.h"

#include "MetaHumanAnimatorScriptingTypes.generated.h"


/** Whether a MetaHuman Performance can be processed now, and why not. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceProcessingReadiness
{
	GENERATED_BODY()

	/** Whether processing can start, as the Performance editor's Process button is enabled. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanProcess = false;

	/**
	 * Why processing cannot start, as the Process button's tooltip says it: the first unmet requirement, for example a
	 * missing Footage Capture Data, Identity or audio. Properties it names ("in the Details panel") are properties of
	 * the Performance. Empty when bCanProcess is true.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	FString Reason;
};

/** The solved head pose of one frame of a MetaHuman Performance. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceHeadPose
{
	GENERATED_BODY()

	/** Animation frame index, as GetAnimationData counts frames: 0 is the first frame of the Performance's animation. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	int32 FrameNumber = 0;

	/** Whether the frame has a solved head pose; frames that were not processed, or failed to solve, have none. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bIsValid = false;

	/**
	 * The head's transform as solved, in the reference camera's space, translation in centimeters: the value an
	 * Animation Sequence export writes as the Head_InRefCameraSpace channel, before the head movement reference frame
	 * is applied. For audio solves, the generated head motion. Identity when bIsValid is false.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	FTransform Transform = FTransform::Identity;
};

/** What a MetaHuman Performance can export now, as the export options the Performance editor enables. */
USTRUCT(BlueprintType)
struct FMetaHumanPerformanceExportCapabilities
{
	GENERATED_BODY()

	/** It has solved face animation. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportFaceAnimation = false;

	/** It has solved body animation. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportBodyAnimation = false;

	/** It has at least one frame with a solved head pose. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportHeadMovement = false;

	/** A Level Sequence export can include the footage video (footage input with an image sequence). */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportVideoTrack = false;

	/** A Level Sequence export can include the depth footage (depth input with a depth sequence). */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportDepthTrack = false;

	/** A Level Sequence export can include the audio. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportAudioTrack = false;

	/** A Level Sequence export can include the Identity (depth input with an Identity whose Face has a valid conformal rig). */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportIdentity = false;

	/** A Level Sequence export can include the camera's lens distortion (footage input with a camera calibration). */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Animator")
	bool bCanExportLensDistortion = false;
};

/**
 * Where a creating function puts its new asset: a content folder and an asset name. Pass {} or empty strings to use
 * the function's defaults.
 */
USTRUCT(BlueprintType)
struct FMetaHumanAnimatorOutputLocation
{
	GENERATED_BODY()

	/**
	 * Content folder for the new asset, as a long package path. Default: empty, which saves beside the source asset
	 * (the footage, or the sound wave). Use the default unless the user specifies an override; otherwise ask before
	 * choosing another folder. Invalid explicit values fail [InvalidParams:PackagePath].
	 */
	UPROPERTY(BlueprintReadWrite, Category = "MetaHuman Animator")
	FString PackagePath;

	/**
	 * Name of the new asset. Default: empty, which derives the name from the source asset: ID_<FootageName> for an
	 * Identity, with a numeric suffix added if that name is taken, and PERF_<SourceName> for a Performance, which fails
	 * [InvalidParams:AssetName] if that name is taken. Use the default unless the user specifies an override; otherwise
	 * ask before choosing another name. A supplied name is treated as exact, so it is rejected rather than silently
	 * renamed if something already occupies it: [InvalidParams:AssetNameInUse] for an Identity, [InvalidParams:AssetName]
	 * for a Performance.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "MetaHuman Animator")
	FString AssetName;
};