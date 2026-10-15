// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
#include "CaptureManagerIngestBlueprintLibrary.h" // FCaptureManagerTakeDirectoryInfo / FCaptureManagerConversionParams (reused)
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "CaptureManagerIngestTools.generated.h"

class UCaptureManagerIngestAsyncResult;

/**
 * Result of a synchronous ingest operation. Acts as a tool-response envelope: the underlying
 * blueprint library returns a nullable UFootageCaptureData* plus an out error string, neither of
 * which survives serialisation back to the assistant on their own. This struct carries both the
 * success path (asset path) and the failure reason (message).
 *
 * Used only by the near-instant IngestCalibration tool; the longer-running video/archive ingests
 * return an async UCaptureManagerIngestAsyncResult instead.
 */
USTRUCT(BlueprintType)
struct FCaptureManagerIngestResult
{
	GENERATED_BODY()

	/** True if the ingest succeeded. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	bool bSuccess = false;

	/** Soft object path of the created FootageCaptureData asset on success; empty on failure. Default: empty. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	FSoftObjectPath CaptureDataAssetPath = FSoftObjectPath();

	/** Human-readable error message on failure. Empty on success. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	FString ErrorMessage;
};

/**
 * Result of ScanForTakes. Output-only - never constructed by a caller. Carries the (possibly capped)
 * entry list alongside enough information to tell a caller whether more takes exist than were returned.
 */
USTRUCT(BlueprintType)
struct FCaptureManagerScanForTakesResult
{
	GENERATED_BODY()

	/**
	 * One entry per directory that contained at least one recognised capture artefact, up to MaxResults
	 * (or all of them if MaxResults was 0). Default: empty.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	TArray<FCaptureManagerTakeDirectoryInfo> Entries;

	/**
	 * Total number of matching directories found before MaxResults was applied. Equal to Entries.Num()
	 * when nothing was truncated. Default: 0.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	int32 TotalFound = 0;

	/**
	 * True when TotalFound exceeded MaxResults and Entries was capped, i.e. more takes exist on disk
	 * than are listed here. Increase MaxResults or narrow SearchDirectory to see the rest. Default: false.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	bool bTruncated = false;
};

/** 
 * Tools for ingesting Capture Manager take data into the project.
 * Video, stereo, LiveLink Face, and take-archive ingests are long-running operations: those tools
 * return an async UCaptureManagerIngestAsyncResult that completes with FCaptureManagerTakeIngestResult
 * containing the created asset's soft object path on success, or an error on failure, when conversion
 * finishes. The editor remains responsive in the meantime.
 * ScanForTakes and IngestCalibration return synchronously; IngestCalibration is
 * near-instant, while ScanForTakes may take several seconds on large or network-mounted directory
 * trees.
 *
 * The async ingest tools are NOT retry-safe: calling one twice with the same path schedules two
 * independent jobs and can create duplicate assets. Read the created asset's path from the result of
 * the first call.
 */
UCLASS(BlueprintType, Hidden)
class UCaptureManagerIngestTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Scans a directory for Capture Manager take content and returns an inventory of what was found.
	 * Call this first to understand the directory structure before deciding which ingest function to use.
	 * Check flags in order: bIsTakeArchive and bIsLiveLinkFace take precedence - when bIsTakeArchive
	 * is true ALL file arrays (VideoFiles/ImageSeqDirs/AudioFiles/CalibrationFiles) are empty because
	 * the .cptake manifest is authoritative. Only inspect the file arrays when both flags are false.
	 *   bIsTakeArchive = true       -> call IngestTakeArchive
	 *   bIsLiveLinkFace = true      -> call IngestLiveLinkFace
	 *   VideoFiles.Num() == 1       -> call IngestMonoVideo
	 *   VideoFiles.Num() == 2       -> call IngestStereoVideo
	 *   ImageSeqDirs.Num() == 2     -> call IngestStereoVideo (two image-sequence folders)
	 *   ImageSeqDirs.Num() == 1     -> call IngestMonoVideo (single image-sequence folder)
	 *   CalibrationFiles.Num() > 0 (and no other artefacts) -> call IngestCalibration for each entry
	 *
	 * This tool reports which files exist, not what is inside them. Call InspectCapturedTake on an entry's
	 * Path, or on one of its VideoFiles, when you need frame rate, timecode, or stream details before choosing
	 * an ingest. When an entry lists several videos and the user has not said which one they mean, ask the user
	 * which video to inspect before calling it.
	 *
	 * This scan is synchronous; on large or network-mounted directory trees it may take several seconds.
	 *
	 * @param SearchDirectory    Absolute path to the root directory to scan.
	 * @param bRecursive         When true, recurses into subdirectories but does not descend below
	 *                           any directory that already contains recognised artefacts (per-branch pruning).
	 * @param MaxResults         Maximum number of entries to return. 0 returns all entries. Use to
	 *                           bound response size on large shoots.
	 * @return Entries (up to MaxResults), TotalFound, and bTruncated - check bTruncated before assuming
	 *         the shoot was fully enumerated; see FCaptureManagerScanForTakesResult.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "CaptureManager|Ingest")
	static FCaptureManagerScanForTakesResult ScanForTakes(
		const FString& SearchDirectory,
		bool bRecursive = true,
		int32 MaxResults = 50
	);

	/**
	 * Starts an asynchronous ingest of a take archive (.cptake file or directory containing one).
	 * Use when ScanForTakes reports bIsTakeArchive = true.
	 *
	 * @param TakeArchivePath    Absolute path to the .cptake file or the directory containing it.
	 * @param ConversionParams   Output format, pixel format, and rotation tuning. Pass a
	 *                           default-constructed FCaptureManagerConversionParams for standard
	 *                           settings. Non-default fields and their legal values:
	 *                           - ImageFormat (ECaptureManagerImageFormat): Png (default), Jpg
	 *                           - AudioFormat (ECaptureManagerAudioFormat): Wav (only legal value)
	 *                           - Rotation (ECaptureManagerRotation): Auto (default), None,
	 *                             CW_90, CW_180, CW_270
	 *                           - PixelFormat (ECaptureManagerPixelFormat): U8_BGRA (default),
	 *                             U8_RGB, U8_BGR, U8_RGBA, U8_I444, U8_I420, U8_NV12,
	 *                             U8_Mono, U16_Mono, F_Mono
	 *                           - ImageFilePrefix, AudioFilePrefix (FString): output filename
	 *                             prefixes, default "frame" and "audio"
	 * @return Pending async result - see the class async-result contract.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Ingest")
	static UCaptureManagerIngestAsyncResult* IngestTakeArchive(
		const FString& TakeArchivePath,
		const FCaptureManagerConversionParams& ConversionParams = FCaptureManagerConversionParams()
	);

	/**
	 * Starts an asynchronous ingest of a single-camera (mono) video file.
	 * Use when ScanForTakes reports exactly one VideoFiles or ImageSeqDirs entry.
	 *
	 * @param VideoFilePath    Absolute path to the video file (.mp4, .mov, etc.).
	 * @param AudioFilePath    Optional absolute path to a separate audio file. Pass empty string
	 *                         to use audio embedded in the video (if present).
	 * @param Slate            Optional slate/take name. Derived from the filename when empty.
	 * @param TakeNumber       Optional take number. Defaults to 1 when less than 1.
	 * @param ConversionParams   See IngestTakeArchive for fields, defaults, and legal values.
	 * @return Pending async result - see the class async-result contract.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Ingest")
	static UCaptureManagerIngestAsyncResult* IngestMonoVideo(
		const FString& VideoFilePath,
		const FString& AudioFilePath,
		const FString& Slate,
		int32 TakeNumber,
		const FCaptureManagerConversionParams& ConversionParams = FCaptureManagerConversionParams()
	);

	/**
	 * Starts an asynchronous ingest of a dual-camera (stereo) video.
	 * Both paths must be the same media type (both files, or both image-sequence folders); pass
	 * image-sequence folder paths as VideoPathA/VideoPathB.
	 *
	 * @param VideoPathA           Absolute path to the primary camera video or image-sequence folder (left, or bottom for a top/bottom rig).
	 * @param VideoPathB           Absolute path to the secondary camera video or image-sequence folder (right, or top for a top/bottom rig).
	 * @param AudioFilePath        Optional absolute path to a separate audio file. Pass empty string
	 *                             to use audio embedded in the primary video (if present).
	 * @param CalibrationFilePath  Optional absolute path to an OpenCV or Unreal calibration JSON file.
	 * @param Slate                Optional slate/take name. Derived from the first video filename when empty.
	 * @param TakeNumber           Optional take number. Defaults to 1 when less than 1.
	 * @param ConversionParams   See IngestTakeArchive for fields, defaults, and legal values.
	 * @return Pending async result - see the class async-result contract.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Ingest")
	static UCaptureManagerIngestAsyncResult* IngestStereoVideo(
		const FString& VideoPathA,
		const FString& VideoPathB,
		const FString& AudioFilePath,
		const FString& CalibrationFilePath,
		const FString& Slate,
		int32 TakeNumber,
		const FCaptureManagerConversionParams& ConversionParams = FCaptureManagerConversionParams()
	);

	/**
	 * Starts an asynchronous ingest of a LiveLink Face capture directory.
	 * Use when ScanForTakes reports bIsLiveLinkFace = true.
	 * Supports both the current .cptake format and the pre-5.6 LiveLink Face format.
	 *
	 * @param TakeDirectoryPath  Absolute path to the directory containing the LiveLink Face data.
	 * @param ConversionParams   See IngestTakeArchive for fields, defaults, and legal values.
	 * @return Pending async result - see the class async-result contract.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Ingest")
	static UCaptureManagerIngestAsyncResult* IngestLiveLinkFace(
		const FString& TakeDirectoryPath,
		const FCaptureManagerConversionParams& ConversionParams = FCaptureManagerConversionParams()
	);

	/**
	 * Ingests a standalone camera calibration file (.json) synchronously.
	 * Auto-detects OpenCV or Unreal calibration format from the JSON structure.
	 * Creates a FootageCaptureData asset with no footage - only a CameraCalibration entry.
	 * This is near-instant, so unlike the video/archive ingests it returns its result directly.
	 *
	 * @param CalibrationFilePath  Absolute path to the calibration JSON file.
	 * @param CalibrationName      Unique name for the output asset. If multiple files share the
	 *                             same filename (e.g. calib.json), use the parent folder name.
	 *                             Fails with an error if an asset named CalibrationName already exists;
	 *                             rename or delete the existing asset first.
	 * @return Result with bSuccess, the created asset's soft object path, and any error message.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Ingest")
	static FCaptureManagerIngestResult IngestCalibration(
		const FString& CalibrationFilePath,
		const FString& CalibrationName
	);
};
