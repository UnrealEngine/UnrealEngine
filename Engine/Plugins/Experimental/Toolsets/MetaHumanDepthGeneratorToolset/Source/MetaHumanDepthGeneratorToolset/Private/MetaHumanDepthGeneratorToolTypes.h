// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
#include "MetaHumanCaptureSource.h" // EMetaHumanCaptureDepthPrecisionType / EMetaHumanCaptureDepthResolutionType

#include "MetaHumanDepthGeneratorToolTypes.generated.h"

/**
 * Optional tuning for GenerateFootageDepth. Pass {} or a default-constructed object and omitted fields
 * retain the defaults documented below. Never substitute 0 for an omitted numeric field.
 */
USTRUCT(BlueprintType)
struct FMetaHumanDepthGenerationOptions
{
	GENERATED_BODY()

	/** Minimum valid capture distance in cm. Default: 10.0 cm. Must be finite, greater than 0, and no more than 200. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	float MinDistanceCm = 10.0f;

	/** Maximum valid capture distance in cm. Default: 25.0 cm. Must be finite, greater than MinDistanceCm, and no more than 200. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	float MaxDistanceCm = 25.0f;

	/** 
	 * How finely depth values are quantized, independent of image resolution. Default: Eightieth. Leave
	 * it at the default unless the user explicitly requests full-precision depth. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	EMetaHumanCaptureDepthPrecisionType DepthPrecision = EMetaHumanCaptureDepthPrecisionType::Eightieth;

	/** 
	 * Pixel dimensions of generated frames, independent of value precision. Default: Full. Leave it at
	 * the default unless the user explicitly requests a smaller or faster result. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	EMetaHumanCaptureDepthResolutionType DepthResolution = EMetaHumanCaptureDepthResolutionType::Full;

	/** Compress generated depth files. Default: true. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	bool bCompressDepthFiles = true;

	/** 
	 * Save generated packages after completion. Default: true. WARNING: the save sweeps the whole
	 * destination content folder recursively and writes out ANY unsaved package it finds there, not only the
	 * assets this call created. With the default DepthAssetPackagePath that folder is the capture's own
	 * folder. If the user may have unsaved work in it, pass false and let them save deliberately. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	bool bSaveAssets = true;

	/** 
	 * Name for the generated depth image-sequence asset, for example Depth_Cap01. Name only: no slashes,
	 * dots, or extension. Default: empty, derive from the footage asset. Names are made unique
	 * automatically; the result path is authoritative. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	FString DepthAssetName;

	/** 
	 * UE content/package folder for the generated asset, for example /Game/Footage. This is not a
	 * filesystem path. Default: empty, derive beside the footage asset. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	FString DepthAssetPackagePath;

	/** 
	 * Absolute filesystem directory for generated depth EXR frames, for example D:/Captures/Cap01/Depth.
	 * This is not a /Game content path. Default: empty, derive beside source footage. If the directory
	 * already exists a numbered sibling is used instead, and a subfolder may be added, so frames may not land
	 * exactly here - the result's DepthFrameDirectory is authoritative. Moving referenced frames afterward
	 * breaks the asset. 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman|Depth")
	FString DepthFrameOutputDirectory;
};

/** Success payload for GenerateFootageDepth; see the verb return contract for Error-before-Value handling. */
USTRUCT(BlueprintType)
struct FMetaHumanDepthGenerationResult
{
	GENERATED_BODY()

	/** 
	 * Soft object path of the generated depth image-sequence asset. It is referenced by both camera slots,
	 * which is the intended stereo mirroring. Default: empty. 
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	FSoftObjectPath DepthImageSequenceAssetPath = FSoftObjectPath();

	/** Soft object path of the generated depth calibration asset now referenced by CaptureData. Default: empty. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	FSoftObjectPath DepthCameraCalibrationAssetPath = FSoftObjectPath();

	/** 
	 * Soft object path of the calibration asset previously referenced by CaptureData. It remains on disk,
	 * but CaptureData now references the generated duplicate. Empty when the capture referenced no
	 * calibration before this call. Independent of the CameraCalibration you passed in; that asset is never
	 * assigned to the capture. Default: empty. 
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	FSoftObjectPath PreviousCameraCalibrationAssetPath = FSoftObjectPath();

	/** Filesystem directory containing generated depth frames. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	FString DepthFrameDirectory;

	/** Number of generated depth frames. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	int32 DepthFrameCount = 0;

	/** 
	 * Whether an automatic save of the created packages was performed, per Options.bSaveAssets. When
	 * false, the assets exist and the capture is repointed in the editor but nothing has been written to
	 * disk yet - tell the user the change is unsaved. Saving is best-effort and reports no per-asset
	 * outcome, so true does not by itself prove every package reached disk. When true, the save also wrote
	 * out any other unsaved package under the destination content folder. 
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	bool bAssetsSaved = false;
};
