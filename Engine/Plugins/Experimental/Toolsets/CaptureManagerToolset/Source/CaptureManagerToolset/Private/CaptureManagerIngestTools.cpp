// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestTools.h"

#include "Results/CaptureManagerIngestAsyncResult.h"
#include "CaptureManagerIngestBlueprintLibrary.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureManagerIngestTools)

namespace UE::CaptureManager::Private
{
/**
	* Creates an async result, binds it to fresh Success/Failure delegates, and hands those delegates
	* to the caller to pass into the matching blueprint library async ingest function. The library may
	* invoke a delegate synchronously (e.g. on an immediate validation failure) before returning, which
	* is safe: Start() roots the result before binding, and the callback unroots it.
	*/
static UCaptureManagerIngestAsyncResult* MakeStartedResult(
	ECaptureManagerIngestType IngestType,
	const FText& SourceName,
	FCaptureManagerIngestSuccess& OutSuccess,
	FCaptureManagerIngestFailed& OutFailure)
{
	UCaptureManagerIngestAsyncResult* Result = NewObject<UCaptureManagerIngestAsyncResult>();
	Result->Start(IngestType, SourceName, OutSuccess, OutFailure);
	return Result;
}

/**
 * Toast label derived from a source path before ingest starts: the leaf folder name for a directory,
 * or the file name without extension for a file. Take metadata is only parsed later on the ingest
 * worker, so this names the source on disk, not the slate recorded in the metadata.
 */
static FText MakePathSourceLabel(const FString& InPath)
{
	FString Path = InPath;
	FPaths::NormalizeDirectoryName(Path);

	// GetBaseFilename would strip a dotted folder name such as "Take.001" as if it were an extension.
	const FString Label = FPaths::DirectoryExists(Path) ? FPaths::GetCleanFilename(Path) : FPaths::GetBaseFilename(Path);
	return FText::AsCultureInvariant(Label);
}

/** Mirrors the video extractors: an explicit slate wins, otherwise the source is named from its path. */
static FText MakeSlateSourceLabel(const FString& InSlate, const FString& InFallbackPath)
{
	return InSlate.IsEmpty() ? MakePathSourceLabel(InFallbackPath) : FText::AsCultureInvariant(InSlate);
}

}

FCaptureManagerScanForTakesResult UCaptureManagerIngestTools::ScanForTakes(
	const FString& SearchDirectory,
	bool bRecursive,
	int32 MaxResults)
{
	FCaptureManagerScanForTakesResult Result;
	Result.Entries = UCaptureManagerIngestBlueprintLibrary::FindTakeDirectories(SearchDirectory, bRecursive);
	Result.TotalFound = Result.Entries.Num();

	// Bound the response so a large shoot cannot flood the assistant's context. 0 means unlimited.
	if (MaxResults > 0 && Result.Entries.Num() > MaxResults)
	{
		Result.Entries.SetNum(MaxResults);
		Result.bTruncated = true;
	}

	return Result;
}

UCaptureManagerIngestAsyncResult* UCaptureManagerIngestTools::IngestTakeArchive(
	const FString& TakeArchivePath,
	const FCaptureManagerConversionParams& ConversionParams)
{
	using namespace UE::CaptureManager::Private;

	FCaptureManagerIngestSuccess OnSuccess;
	FCaptureManagerIngestFailed OnFailure;
	UCaptureManagerIngestAsyncResult* Result = MakeStartedResult(
		ECaptureManagerIngestType::TakeArchive, MakePathSourceLabel(TakeArchivePath), OnSuccess, OnFailure);

	Result->IngestId = UCaptureManagerIngestBlueprintLibrary::IngestTakeArchiveWithProgress(
		TakeArchivePath, ConversionParams, OnSuccess, OnFailure, Result->MakeConversionProgressCallback());
	return Result;
}

UCaptureManagerIngestAsyncResult* UCaptureManagerIngestTools::IngestMonoVideo(
	const FString& VideoFilePath,
	const FString& AudioFilePath,
	const FString& Slate,
	int32 TakeNumber,
	const FCaptureManagerConversionParams& ConversionParams)
{
	using namespace UE::CaptureManager::Private;

	FCaptureManagerIngestSuccess OnSuccess;
	FCaptureManagerIngestFailed OnFailure;
	UCaptureManagerIngestAsyncResult* Result = MakeStartedResult(
		ECaptureManagerIngestType::MonoVideo, MakeSlateSourceLabel(Slate, VideoFilePath), OnSuccess, OnFailure);

	Result->IngestId = UCaptureManagerIngestBlueprintLibrary::IngestMonoVideoWithProgress(
		VideoFilePath, AudioFilePath, Slate, TakeNumber, ConversionParams, OnSuccess, OnFailure, Result->MakeConversionProgressCallback());
	return Result;
}

UCaptureManagerIngestAsyncResult* UCaptureManagerIngestTools::IngestStereoVideo(
	const FString& VideoPathA,
	const FString& VideoPathB,
	const FString& AudioFilePath,
	const FString& CalibrationFilePath,
	const FString& Slate,
	int32 TakeNumber,
	const FCaptureManagerConversionParams& ConversionParams)
{
	using namespace UE::CaptureManager::Private;

	FCaptureManagerIngestSuccess OnSuccess;
	FCaptureManagerIngestFailed OnFailure;
	UCaptureManagerIngestAsyncResult* Result = MakeStartedResult(
		ECaptureManagerIngestType::StereoVideo, MakeSlateSourceLabel(Slate, VideoPathA), OnSuccess, OnFailure);

	Result->IngestId = UCaptureManagerIngestBlueprintLibrary::IngestStereoVideoWithProgress(
		VideoPathA, VideoPathB, AudioFilePath, CalibrationFilePath, Slate, TakeNumber, ConversionParams, OnSuccess, OnFailure,
		Result->MakeConversionProgressCallback());
	return Result;
}

UCaptureManagerIngestAsyncResult* UCaptureManagerIngestTools::IngestLiveLinkFace(
	const FString& TakeDirectoryPath,
	const FCaptureManagerConversionParams& ConversionParams)
{
	using namespace UE::CaptureManager::Private;

	FCaptureManagerIngestSuccess OnSuccess;
	FCaptureManagerIngestFailed OnFailure;
	UCaptureManagerIngestAsyncResult* Result = MakeStartedResult(
		ECaptureManagerIngestType::LiveLinkFace, MakePathSourceLabel(TakeDirectoryPath), OnSuccess, OnFailure);

	Result->IngestId = UCaptureManagerIngestBlueprintLibrary::IngestLiveLinkFaceWithProgress(
		TakeDirectoryPath, ConversionParams, OnSuccess, OnFailure, Result->MakeConversionProgressCallback());
	return Result;
}

FCaptureManagerIngestResult UCaptureManagerIngestTools::IngestCalibration(
	const FString& CalibrationFilePath,
	const FString& CalibrationName)
{
	FText Error;
	UFootageCaptureData* Asset = UCaptureManagerIngestBlueprintLibrary::IngestCalibrationSync(
		CalibrationFilePath, CalibrationName, Error);

	FCaptureManagerIngestResult Result;
	if (Asset)
	{
		Result.bSuccess             = true;
		Result.CaptureDataAssetPath = FSoftObjectPath(Asset);
	}
	else
	{
		Result.bSuccess     = false;
		Result.ErrorMessage = Error.ToString();
	}
	return Result;
}
