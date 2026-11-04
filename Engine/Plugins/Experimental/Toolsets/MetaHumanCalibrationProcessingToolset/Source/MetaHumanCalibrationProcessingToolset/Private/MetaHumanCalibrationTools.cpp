// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationTools.h"
#include "Results/MetaHumanCalibrationAsyncResult.h"

#include "MetaHumanCalibrationGenerator.h"
#include "MetaHumanCalibrationAutoFrameSelector.h"
#include "MetaHumanCalibrationGeneratorConfig.h"
#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanAreaOfInterest.h"

#include "CaptureData.h"
#include "CameraCalibration.h"
#include "ImageSequenceUtils.h"
#include "ImgMediaSource.h"

#include "Async/Async.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/Ticker.h"
#include "Misc/PackageName.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCalibrationTools)

namespace UE::MetaHumanCalibrationToolset::Private
{
	// Errors are STRING-ONLY (base class Error channel; no separate machine-readable code). The
	// classification that used to be an enum is encoded as a leading "[Label] " prefix on the message,
	// so every failure still answers what failed / whose fault / what to do next in one human-readable
	// string. Labels below double as the caller-facing classification.
	namespace ErrorLabel
	{
		static constexpr int32 MinimumCalibrationFrames = 3;

		static const TCHAR* InvalidCaptureData = TEXT("InvalidCaptureData");
		static const TCHAR* MismatchedVideos   = TEXT("MismatchedVideos");
		static const TCHAR* ZeroOrBadFrameRate = TEXT("ZeroOrBadFrameRate");
		static const TCHAR* InvalidBoardConfig = TEXT("InvalidBoardConfig");
		static const TCHAR* InvalidOptions     = TEXT("InvalidOptions");
		static const TCHAR* InsufficientFrames = TEXT("InsufficientFrames");
		static const TCHAR* FrameResolutionFailed = TEXT("FrameResolutionFailed");
		static const TCHAR* ChessboardNotFound = TEXT("ChessboardNotFound");
		static const TCHAR* SolverError        = TEXT("SolverError");
		static const TCHAR* AssetResolutionFailed = TEXT("AssetResolutionFailed");
	}

	/** Compose a classified, model-facing error string: "[Label] message". */
	static FString FormatToolError(const TCHAR* InLabel, const FString& InMessage)
	{
		return FString::Printf(TEXT("[%s] %s"), InLabel, *InMessage);
	}

	/** Result of the cheap synchronous validation gate. On failure, Message is the fully-composed
	 *  "[Label] ..." string ready to hand straight to SetError. */
	struct FGateResult
	{
		bool bOk = true;
		FString Message;
		FIntVector2 CameraASize;
		FIntVector2 CameraBSize;

		static FGateResult Ok(const FIntVector2& InCameraASize, const FIntVector2& InCameraBSize)
		{
			FGateResult Result;
			Result.CameraASize = InCameraASize;
			Result.CameraBSize = InCameraBSize;
			return Result;
		}
		static FGateResult Fail(const TCHAR* InLabel, const FString& InMessage)
		{
			return FGateResult{ false, FormatToolError(InLabel, InMessage) };
		}
	};

	/** Pixelize a normalized region against a camera's real image size to build the lower layer's AOI. */
	static FMetaHumanAreaOfInterest PixelizeRegion(const FCalibrationRegionOfInterest& InRegion, const FIntVector2& InImageSize)
	{
		const double W = static_cast<double>(InImageSize.X);
		const double H = static_cast<double>(InImageSize.Y);

		FMetaHumanAreaOfInterest AreaOfInterest;
		AreaOfInterest.TopLeft = FVector2D(FMath::RoundToInt(InRegion.MinX * W), FMath::RoundToInt(InRegion.MinY * H));
		AreaOfInterest.BottomRight = FVector2D(FMath::RoundToInt(InRegion.MaxX * W), FMath::RoundToInt(InRegion.MaxY * H));
		return AreaOfInterest;
	}

	/** Cheap, metadata-only validation. Runs on the calling (game) thread before any worker starts. */
	static FGateResult RunValidationGate(
		const UFootageCaptureData* InCaptureData,
		const FCalibrationBoardConfig& InBoardConfig,
		const FCalibrationOptions& InOptions,
		bool bIsGenerate)
	{
		// Capture data present + stereo (>= 2 image sequences), each a valid ImgMediaSource.
		if (!IsValid(InCaptureData))
		{
			return FGateResult::Fail(ErrorLabel::InvalidCaptureData,
				TEXT("The capture data asset is null or unloadable. Pass a valid stereo UFootageCaptureData asset."));
		}

		if (InCaptureData->ImageSequences.Num() < 2)
		{
			return FGateResult::Fail(ErrorLabel::InvalidCaptureData,
				FString::Printf(TEXT("Stereo calibration expects 2 camera streams, but the capture has %d. Provide a two-camera stereo capture."),
					InCaptureData->ImageSequences.Num()));
		}

		const UImgMediaSource* CameraA = InCaptureData->ImageSequences[0];
		const UImgMediaSource* CameraB = InCaptureData->ImageSequences[1];
		if (!IsValid(CameraA) || !IsValid(CameraB))
		{
			return FGateResult::Fail(ErrorLabel::InvalidCaptureData,
				TEXT("One or both camera image sequences on the capture are invalid. Re-ingest the capture."));
		}

		// Board config validity (mirror CheckConfigValidity: positive, non-zero).
		if (InBoardConfig.BoardPatternWidth <= 0 || InBoardConfig.BoardPatternHeight <= 0
			|| FMath::IsNearlyZero(InBoardConfig.BoardSquareSizeCm) || InBoardConfig.BoardSquareSizeCm < 0.0f || !FMath::IsFinite(InBoardConfig.BoardSquareSizeCm))
		{
			return FGateResult::Fail(ErrorLabel::InvalidBoardConfig,
				TEXT("BoardConfig is invalid: square counts must be >= 1 and square size must be > 0 cm."));
		}

		if (InBoardConfig.BoardPatternWidth == InBoardConfig.BoardPatternHeight
			|| (InBoardConfig.BoardPatternWidth % 2 == InBoardConfig.BoardPatternHeight % 2))
		{
			return FGateResult::Fail(ErrorLabel::InvalidBoardConfig,
				TEXT("BoardConfig is symmetrical (both dimensions have the same parity or are equal). Symmetrical chessboards cause 180-degree orientation ambiguity and stereo calibration failure. Use an asymmetric board with one odd and one even dimension (e.g. 11x16)."));
		}

		// Region sanity for both cameras (Min in [0,1], Max in [0,1], Min < Max).
		auto CheckRegion = [](const FCalibrationRegionOfInterest& R, const TCHAR* Which) -> TOptional<FString>
		{
			const bool bBounds = R.MinX >= 0.0f && R.MinY >= 0.0f && R.MaxX <= 1.0f && R.MaxY <= 1.0f;
			const bool bOrder = R.MaxX > R.MinX && R.MaxY > R.MinY;
			if (!bBounds || !bOrder)
			{
				return FString::Printf(TEXT("%s must be fractions in 0..1 with Max > Min."), Which);
			}
			return {};
		};
		if (TOptional<FString> Err = CheckRegion(InOptions.RegionCameraA, TEXT("RegionCameraA")))
		{
			return FGateResult::Fail(ErrorLabel::InvalidOptions, Err.GetValue());
		}
		if (TOptional<FString> Err = CheckRegion(InOptions.RegionCameraB, TEXT("RegionCameraB")))
		{
			return FGateResult::Fail(ErrorLabel::InvalidOptions, Err.GetValue());
		}

		if (InOptions.MaximumEdgeBlurPercent <= 0.0f || InOptions.MaximumEdgeBlurPercent > 100.0f || !FMath::IsFinite(InOptions.MaximumEdgeBlurPercent))
		{
			return FGateResult::Fail(ErrorLabel::InvalidOptions,
				TEXT("MaximumEdgeBlurPercent must be greater than 0 and no greater than 100. Pass the recommended default of 8.0 or another value in that range."));
		}

		if (bIsGenerate)
		{
			if (InOptions.SelectedFrames.Num() < ErrorLabel::MinimumCalibrationFrames)
			{
				return FGateResult::Fail(ErrorLabel::InvalidOptions,
					TEXT("GenerateCalibration requires at least 3 curated SelectedFrames. Call ProposeCalibrationFrames first, inspect and prune its FrameIndices, then pass the retained frames here."));
			}
		}

		// Per-camera frame rate must be non-zero (would crash the solver) and videos must match on
		// frame rate / resolution / timecode. Read metadata only.
		FIntVector2 SizeA(0, 0), SizeB(0, 0);
		int32 NumA = 0, NumB = 0;
		const bool bHasCameraAInfo = FImageSequenceUtils::GetImageSequenceInfoFromAsset(CameraA, SizeA, NumA);
		const bool bHasCameraBInfo = FImageSequenceUtils::GetImageSequenceInfoFromAsset(CameraB, SizeB, NumB);
		if (!bHasCameraAInfo || !bHasCameraBInfo)
		{
			return FGateResult::Fail(ErrorLabel::InvalidCaptureData,
				TEXT("Could not read image-sequence metadata from one or both camera streams. Re-ingest or repair the capture."));
		}

		const FFrameRate RateA = CameraA->FrameRateOverride;
		const FFrameRate RateB = CameraB->FrameRateOverride;
		if (RateA.Numerator == 0 || RateA.Denominator == 0 || RateB.Numerator == 0 || RateB.Denominator == 0)
		{
			return FGateResult::Fail(ErrorLabel::ZeroOrBadFrameRate,
				TEXT("A camera stream has a zero/invalid frame rate. Set a valid frame rate on the media source before calibrating."));
		}

		if (SizeA != SizeB)
		{
			return FGateResult::Fail(ErrorLabel::MismatchedVideos,
				FString::Printf(TEXT("The two cameras differ in resolution (%dx%d vs %dx%d). Fix the capture streams."),
					SizeA.X, SizeA.Y, SizeB.X, SizeB.Y));
		}

		if (bIsGenerate)
		{
			for (const int32 FrameIndex : InOptions.SelectedFrames)
			{
				if (FrameIndex < 0 || FrameIndex >= FMath::Min(NumA, NumB))
				{
					return FGateResult::Fail(ErrorLabel::InvalidOptions,
						FString::Printf(TEXT("SelectedFrames contains frame index %d, but the two-camera capture supports %d shared frames. Pass non-negative indices within the shared range returned by ProposeCalibrationFrames."), FrameIndex, FMath::Min(NumA, NumB)));
				}
			}
		}
		if (RateA != RateB)
		{
			return FGateResult::Fail(ErrorLabel::MismatchedVideos,
				TEXT("The two cameras differ in frame rate. Fix the capture streams so both cameras match."));
		}
		if (CameraA->StartTimecode != CameraB->StartTimecode)
		{
			return FGateResult::Fail(ErrorLabel::MismatchedVideos,
				TEXT("The two cameras differ in start timecode. Fix the capture streams so both cameras align."));
		}

		return FGateResult::Ok(SizeA, SizeB);
	}

	/** Build the raw Generator options UObject from the flattened veneer options. */
	static UMetaHumanCalibrationGeneratorOptions* BuildRawOptions(
		const UFootageCaptureData* InCaptureData,
		const FCalibrationOptions& InOptions,
		const FIntVector2& InCameraASize,
		const FIntVector2& InCameraBSize)
	{
		UMetaHumanCalibrationGeneratorOptions* Raw = NewObject<UMetaHumanCalibrationGeneratorOptions>();

		Raw->AssetName = InOptions.AssetName.IsEmpty()
			? (FString(TEXT("CC_")) + InCaptureData->GetName())
			: InOptions.AssetName;

		FString PackagePath = InOptions.PackagePath;
		if (PackagePath.IsEmpty())
		{
			// Default to the content folder of the input capture asset.
			PackagePath = FPackageName::GetLongPackagePath(InCaptureData->GetOutermost()->GetName());
		}
		Raw->PackagePath.Path = PackagePath;

		Raw->SelectedFrames = InOptions.SelectedFrames;
		Raw->MaximumEdgeBlurPercent = InOptions.MaximumEdgeBlurPercent;
		Raw->bAutoSaveAssets = InOptions.bAutoSaveAssets;

		// AOI: build the forwarded array exactly length-2, in [A=0, B=1] order matching ImageSequences[0]/[1].
		Raw->AreaOfInterestsForCameras.Reset(2);
		Raw->AreaOfInterestsForCameras.Add(PixelizeRegion(InOptions.RegionCameraA, InCameraASize));
		Raw->AreaOfInterestsForCameras.Add(PixelizeRegion(InOptions.RegionCameraB, InCameraBSize));

		return Raw;
	}

	/** Build the raw Generator config UObject from the flattened board config. */
	static UMetaHumanCalibrationGeneratorConfig* BuildRawConfig(const FCalibrationBoardConfig& InBoardConfig)
	{
		UMetaHumanCalibrationGeneratorConfig* Raw = NewObject<UMetaHumanCalibrationGeneratorConfig>();
		Raw->BoardPatternWidth = InBoardConfig.BoardPatternWidth;
		Raw->BoardPatternHeight = InBoardConfig.BoardPatternHeight;
		Raw->BoardSquareSize = InBoardConfig.BoardSquareSizeCm;
		return Raw;
	}
}

using namespace UE::MetaHumanCalibrationToolset::Private;

UMetaHumanCalibrateAsyncResult* UMetaHumanCalibrationTools::GenerateCalibration(
	UFootageCaptureData* CaptureData,
	FCalibrationBoardConfig BoardConfig,
	FCalibrationOptions Options)
{
	using namespace UE::AsyncFunctionResult;

	// Cheap synchronous gate first. On failure, complete immediately - no worker.
	const FGateResult Gate = RunValidationGate(CaptureData, BoardConfig, Options, /*bIsGenerate*/ true);
	if (!Gate.bOk)
	{
		return MakeErrorResult<UMetaHumanCalibrateAsyncResult>(Gate.Message);
	}

	// Empty PackagePath falls back to the input capture asset's own (already-valid) folder in
	// BuildRawOptions, so only a caller-supplied path needs to be checked here.
	if (!Options.PackagePath.IsEmpty() && !UToolsetLibrary::ValidateAssetPath(Options.PackagePath))
	{
		return MakeErrorResult<UMetaHumanCalibrateAsyncResult>(TEXT("PackagePath is outside this project's valid asset roots."));
	}

	UMetaHumanCalibrateAsyncResult* Result = NewObject<UMetaHumanCalibrateAsyncResult>();

	// Build the raw UObjects on the game thread (NewObject), then hand strong refs to the worker so a
	// late game-thread asset-creation task never writes into freed state.
	TStrongObjectPtr<UFootageCaptureData> CaptureRef(CaptureData);
	TStrongObjectPtr<UMetaHumanCalibrationGeneratorConfig> ConfigRef(BuildRawConfig(BoardConfig));
	TStrongObjectPtr<UMetaHumanCalibrationGeneratorOptions> OptionsRef(BuildRawOptions(CaptureData, Options, Gate.CameraASize, Gate.CameraBSize));
	TStrongObjectPtr<UMetaHumanCalibrationGenerator> GeneratorRef(NewObject<UMetaHumanCalibrationGenerator>());
	Result->Start();
	TStrongObjectPtr<UMetaHumanCalibrateAsyncResult> ResultRef(Result);

	Async(EAsyncExecution::ThreadPool,
		[CaptureRef, ConfigRef, OptionsRef, GeneratorRef, ResultRef]() mutable
		{
			UFootageCaptureData* Capture = CaptureRef.Get();
			UMetaHumanCalibrationGenerator* Generator = GeneratorRef.Get();
			UMetaHumanCalibrationGeneratorConfig* Config = ConfigRef.Get();
			UMetaHumanCalibrationGeneratorOptions* RawOptions = OptionsRef.Get();
			UMetaHumanCalibrateAsyncResult* Res = ResultRef.Get();

			// Two terminal states only: SetValue OR SetError, mutually exclusive. Fail composes the
			// classified "[Label] ..." string and completes with the base Error channel.
			auto Fail = [&](const TCHAR* Label, const FString& Msg)
			{
				Res->SetError(FormatToolError(Label, Msg));
				Res->Finish();
			};

			// Drive the stateful sequence in the correct order ourselves; never expose it.
			if (!Generator->Init(Config))
			{
				// SolverError recovery text comes from GetLastError() (destructive read once).
				const FString LastError = Generator->GetLastError();
				Fail(ErrorLabel::SolverError,
					LastError.IsEmpty()
						? TEXT("Stereo calibrator failed to initialize for the given board configuration (internal solver error); escalate.")
						: LastError);
				return;
			}

			if (!Generator->ConfigureCameras(Capture))
			{
				const FString LastError = Generator->GetLastError();
				Fail(ErrorLabel::InvalidCaptureData,
					LastError.IsEmpty() ? TEXT("Failed to configure the stereo cameras from the capture.") : LastError);
				return;
			}

			const bool bProcessOk = Generator->Process(Capture, RawOptions);
			if (!bProcessOk)
			{
				const TCHAR* Label = ErrorLabel::SolverError;
				FMetaHumanCalibrationGeneratorError GeneratorError = Generator->GetLastErrorStruct();

				FString Message = TEXT("Calibration failed.");
				if (!GeneratorError.Message.IsEmpty())
				{
					Message = GeneratorError.Message;
				}

				switch (GeneratorError.Code)
				{
				case EMetaHumanCalibrationGeneratorErrorCode::InvalidConfig:
					Label = ErrorLabel::InvalidBoardConfig;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::InvalidCaptureData:
					Label = ErrorLabel::InvalidCaptureData;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::InvalidOptions:
					Label = ErrorLabel::InvalidOptions;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::FrameResolutionFailed:
					Label = ErrorLabel::FrameResolutionFailed;
					Message = TEXT("The frame resolver could not be built from this capture data - the capture asset itself is unusable, not the footage content. Re-ingest or repair the UFootageCaptureData asset (this is not fixed by adding frames or loosening the edge-blur percentage).");
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::NoMatchingFrames:
					Label = ErrorLabel::InsufficientFrames;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::InsufficientFrames:
					Label = ErrorLabel::ChessboardNotFound;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::AssetCreationFailed:
					Label = ErrorLabel::AssetResolutionFailed;
					break;

				case EMetaHumanCalibrationGeneratorErrorCode::CalibrationFailed:
				case EMetaHumanCalibrationGeneratorErrorCode::None:
				case EMetaHumanCalibrationGeneratorErrorCode::Unknown:
					break;
				}

				Fail(Label, Message);
				return;
			}

			const double RMSError = Generator->GetLastRMSError();

			const UCameraCalibration* Created = nullptr;
			if (!Capture->CameraCalibrations.IsEmpty())
			{
				Created = Capture->CameraCalibrations.Last();
			}
	
			if (Created)
			{
				FMetaHumanCalibrateResult Payload;
				Payload.RMSError = RMSError;
				Payload.CalibrationAssetPath = FSoftObjectPath(Created);
				ResultRef->SetValue(MoveTemp(Payload));
			}
			else
			{
				ResultRef->SetError(FormatToolError(
					ErrorLabel::AssetResolutionFailed,
					TEXT("The calibration solve succeeded but the created asset could not be located; escalate.")));
			}

			ResultRef->Finish();
		});

	return Result;
}

UMetaHumanProposeFramesAsyncResult* UMetaHumanCalibrationTools::ProposeCalibrationFrames(
	UFootageCaptureData* CaptureData,
	FCalibrationBoardConfig BoardConfig,
	FCalibrationOptions Options)
{
	using namespace UE::AsyncFunctionResult;

	const FGateResult Gate = RunValidationGate(CaptureData, BoardConfig, Options, /*bIsGenerate*/ false);
	if (!Gate.bOk)
	{
		return MakeErrorResult<UMetaHumanProposeFramesAsyncResult>(Gate.Message);
	}

	UMetaHumanProposeFramesAsyncResult* Result = NewObject<UMetaHumanProposeFramesAsyncResult>();

	TStrongObjectPtr<UFootageCaptureData> CaptureRef(CaptureData);
	TStrongObjectPtr<UMetaHumanCalibrationGeneratorConfig> ConfigRef(BuildRawConfig(BoardConfig));
	TStrongObjectPtr<UMetaHumanCalibrationGeneratorOptions> OptionsRef(BuildRawOptions(CaptureData, Options, Gate.CameraASize, Gate.CameraBSize));
	// Pre-create the frame selector on the game thread - NewObject is not safe from a worker.
	TStrongObjectPtr<UMetaHumanCalibrationAutoFrameSelector> SelectorRef(NewObject<UMetaHumanCalibrationAutoFrameSelector>());

	Result->Start();
	TStrongObjectPtr<UMetaHumanProposeFramesAsyncResult> ResultRef(Result);

	Async(EAsyncExecution::ThreadPool,
		[CaptureRef, ConfigRef, OptionsRef, SelectorRef, ResultRef]() mutable
		{
			UMetaHumanProposeFramesAsyncResult* Res = ResultRef.Get();

			TArray<int32> Selected = SelectorRef->Run(CaptureRef.Get(), ConfigRef.Get(), OptionsRef.Get());

			if (Selected.Num() < ErrorLabel::MinimumCalibrationFrames)
			{
				Res->SetError(FormatToolError(
					ErrorLabel::ChessboardNotFound,
					TEXT("Automatic frame selection found fewer than 3 usable frames with a clearly visible chessboard. Re-shoot with a clearer, closer board, or narrow RegionCameraA/B.")));
			}
			else
			{
				FMetaHumanProposeFramesResult Payload;
				Payload.FrameCount = Selected.Num();
				Payload.FrameIndices = MoveTemp(Selected);
				Res->SetValue(MoveTemp(Payload));
			}
			Res->Finish();
		});

	return Result;
}
