// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGeneratorTools.h"

#include "Results/MetaHumanDepthGeneratorAsyncResult.h"

#include "CameraCalibration.h"
#include "CaptureData.h"
#include "ImgMediaSource.h"
#include "MetaHumanDepthGenerationService.h"
#include "Utils/MetaHumanToolsetNotifier.h"

#include "Async/Async.h"
#include "HAL/CriticalSection.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanDepthGeneratorTools)

#define LOCTEXT_NAMESPACE "MetaHumanDepthGeneratorTools"

namespace UE::MetaHuman::DepthGeneratorTool::Private
{

/**
 * Captures on which generation is currently running, so a second dispatch for the same capture is
 * rejected instead of racing the first over the same output directory and capture-data fields.
 *
 * Entries are added on the game thread before dispatch and removed by the worker once generation ends.
 * The lock is held only around the set operations, never across generation.
 */
static FCriticalSection InFlightCaptureLock;
static TSet<FSoftObjectPath> InFlightCaptures;

static bool TryBeginGeneration(const FSoftObjectPath& InCapturePath)
{
	FScopeLock Lock(&InFlightCaptureLock);

	if (InFlightCaptures.Contains(InCapturePath))
	{
		return false;
	}

	InFlightCaptures.Add(InCapturePath);
	return true;
}

static void EndGeneration(const FSoftObjectPath& InCapturePath)
{
	FScopeLock Lock(&InFlightCaptureLock);
	InFlightCaptures.Remove(InCapturePath);
}

/** Builds the classified, bracket-prefixed Error string the tool contract promises. */
static FString MakeFailure(const TCHAR* InLabel, const FString& InDetail)
{
	return FString::Printf(TEXT("[%s] %s"), InLabel, *InDetail);
}

/**
 * Maps a service error onto the tool's contract labels.
 *
 * The service reports a typed code, so the label is derived from that code rather than by matching on
 * message text; the service's own message is carried through as the detail.
 */
static FString MakeFailure(const DepthGeneration::FDepthGenerationError& InError)
{
	const TCHAR* Label = TEXT("PipelineFailed");

	// Appended after the service's message where the service names a fault but no next move. The service
	// writes for an editor user watching a dialog; the model needs to be told what to do about it.
	const TCHAR* Recovery = nullptr;

	switch (InError.Code)
	{
	case DepthGeneration::EDepthGenerationErrorCode::DepthProcessingUnavailable:
		Label = TEXT("FaceTrackerPluginMissing");
		break;

	case DepthGeneration::EDepthGenerationErrorCode::InvalidFootage:
		Label = TEXT("NotStereoFootage");
		break;

	case DepthGeneration::EDepthGenerationErrorCode::InvalidCalibration:
		// The service raises this for a null OR a non-stereo calibration, but the tool rejects null before
		// dispatch, so the only cause reachable from here is a calibration that WAS supplied and describes
		// fewer than two cameras. Labelling it CalibrationMissing would tell the model it omitted an
		// argument it actually passed, and send it back round the same failure.
		Label = TEXT("CalibrationNotStereo");
		Recovery = TEXT("Depth reconstruction needs a stereo calibration describing at least two cameras. Ask the user for a different calibration asset; do not choose a replacement yourself.");
		break;

	case DepthGeneration::EDepthGenerationErrorCode::InvalidParameters:
		// The service also raises this for empty output paths, which belong to the tool's own
		// InvalidOutputPath category. Unreachable today because TryDeriveOutputPaths guarantees all three
		// are non-empty; if that gate is ever relaxed, split this case rather than letting one fault report
		// under two labels depending on which layer catches it.
		Label = TEXT("InvalidOptions");
		break;

	case DepthGeneration::EDepthGenerationErrorCode::AssetCreationFailed:
		Label = TEXT("AssetCreationFailed");
		Recovery = TEXT("Depth frames were written and then deleted, but a partially created depth asset may remain in the target content folder. The capture asset was not modified. Check the folder is writable and not locked in source control, then retry.");
		break;

	case DepthGeneration::EDepthGenerationErrorCode::Canceled:
		Label = TEXT("Canceled");
		Recovery = TEXT("Depth generation was canceled by the user before it finished and any incomplete depth frame output was cleaned up. Tell the user it was canceled. Do not retry or re-invoke this tool unless the user explicitly asks to run it again.");
		break;
	case DepthGeneration::EDepthGenerationErrorCode::PipelineFailed:
	default:
		break;
	}

	const FString Detail = Recovery
		? FString::Printf(TEXT("%s: %s"), *InError.Message, Recovery)
		: InError.Message;

	return MakeFailure(Label, Detail);
}

/** Rejects the distance range the model actually filled in, before any work starts. */
static bool IsDistanceRangeValid(const FMetaHumanDepthGenerationOptions& InOptions, FString& OutReason)
{
	// The service admits a zero minimum and applies no upper bound. The tool is deliberately stricter so
	// that a zero-filled omitted parameter fails loudly here instead of silently producing noisy depth.
	static constexpr float MaxSupportedDistanceCm = 200.0f;

	if (!FMath::IsFinite(InOptions.MinDistanceCm) || !FMath::IsFinite(InOptions.MaxDistanceCm))
	{
		OutReason = TEXT("MinDistanceCm and MaxDistanceCm must be finite numbers.");
		return false;
	}

	if (InOptions.MinDistanceCm <= 0.0f)
	{
		OutReason = FString::Printf(
			TEXT("MinDistanceCm must be greater than 0, but %.3f was given. Omit the field to use the default of 10 cm."),
			InOptions.MinDistanceCm);
		return false;
	}

	if (InOptions.MaxDistanceCm <= InOptions.MinDistanceCm)
	{
		OutReason = FString::Printf(
			TEXT("MaxDistanceCm (%.3f) must be greater than MinDistanceCm (%.3f)."),
			InOptions.MaxDistanceCm, InOptions.MinDistanceCm);
		return false;
	}

	if (InOptions.MaxDistanceCm > MaxSupportedDistanceCm)
	{
		OutReason = FString::Printf(
			TEXT("MaxDistanceCm (%.3f) exceeds the supported maximum of %.0f cm."),
			InOptions.MaxDistanceCm, MaxSupportedDistanceCm);
		return false;
	}

	return true;
}

/**
 * Rejects the two path shapes that are easy to confuse: a content path given where a filesystem
 * directory belongs, and the reverse.
 */
static bool AreOutputPathsValid(const FMetaHumanDepthGenerationOptions& InOptions, FString& OutReason)
{
	if (!InOptions.DepthAssetName.IsEmpty())
	{
		FText InvalidNameReason;
		if (!FName::IsValidXName(InOptions.DepthAssetName, INVALID_OBJECTNAME_CHARACTERS, &InvalidNameReason))
		{
			OutReason = FString::Printf(
				TEXT("DepthAssetName '%s' is not a plain asset name: %s Pass a name only, with no slashes, dots or extension."),
				*InOptions.DepthAssetName, *InvalidNameReason.ToString());
			return false;
		}
	}

	if (!InOptions.DepthAssetPackagePath.IsEmpty() && !FPackageName::IsValidPath(InOptions.DepthAssetPackagePath))
	{
		OutReason = FString::Printf(
			TEXT("DepthAssetPackagePath '%s' is not a UE content folder. Pass a mounted content path such as /Game/Footage, not a filesystem directory."),
			*InOptions.DepthAssetPackagePath);
		return false;
	}

	if (!InOptions.DepthAssetPackagePath.IsEmpty() && !UToolsetLibrary::ValidateAssetPath(InOptions.DepthAssetPackagePath))
	{
		OutReason = FString::Printf(
			TEXT("DepthAssetPackagePath '%s' is outside this project's valid asset roots."),
			*InOptions.DepthAssetPackagePath);
		return false;
	}

	if (!InOptions.DepthFrameOutputDirectory.IsEmpty())
	{
		// IsValidLongPackageName validates a package NAME, not a folder, so a directory with a trailing slash
		// (e.g. "/Game/Foo/") reads as invalid and silently defeats this guard. IsValidPath is a mount-root
		// prefix test and is trailing-slash insensitive, so it correctly detects a UE content path either way.
		FString Directory = InOptions.DepthFrameOutputDirectory;
		while (Directory.EndsWith(TEXT("/")) || Directory.EndsWith(TEXT("\\")))
		{
			Directory.LeftChopInline(1);
		}

		if (FPackageName::IsValidPath(Directory))
		{
			OutReason = FString::Printf(
				TEXT("DepthFrameOutputDirectory '%s' is a UE content path. Pass an absolute filesystem directory such as D:/Captures/Take01/Depth."),
				*InOptions.DepthFrameOutputDirectory);
			return false;
		}
	}

	return true;
}

/**
 * Fills the fields the service requires to be non-empty, matching the defaults the editor window offers
 * so both entry points produce output in the same place.
 *
 * Game thread only: reads the capture's package and outer.
 */
static bool TryDeriveOutputPaths(
	const UFootageCaptureData* InCaptureData,
	const FMetaHumanDepthGenerationOptions& InOptions,
	DepthGeneration::FDepthGenerationParameters& OutParameters,
	FString& OutReason)
{
	check(IsInGameThread());

	const FString DefaultName = InCaptureData->GetName() + TEXT("_DepthSequence");

	OutParameters.DepthAssetName = InOptions.DepthAssetName.IsEmpty() ? DefaultName : InOptions.DepthAssetName;

	if (InOptions.DepthAssetPackagePath.IsEmpty())
	{
		const UObject* Outer = InCaptureData->GetOuter();
		if (!Outer)
		{
			OutReason = TEXT("The capture asset has no package, so no default output folder can be derived.");
			return false;
		}

		OutParameters.PackagePath = FPaths::GetPath(Outer->GetName());
	}
	else
	{
		OutParameters.PackagePath = InOptions.DepthAssetPackagePath;
	}

	if (InOptions.DepthFrameOutputDirectory.IsEmpty())
	{
		const UPackage* Package = InCaptureData->GetPackage();
		const FString LocalFullPath = Package ? Package->GetLoadedPath().GetLocalFullPath() : FString();

		if (LocalFullPath.IsEmpty())
		{
			OutReason = TEXT("The capture asset has never been saved, so no default depth frame directory can be derived. Save the capture, or pass Options.DepthFrameOutputDirectory.");
			return false;
		}

		OutParameters.ImageSequenceRootPath = FPaths::GetPath(FPaths::ConvertRelativePathToFull(LocalFullPath)) / DefaultName;
	}
	else
	{
		OutParameters.ImageSequenceRootPath = InOptions.DepthFrameOutputDirectory;
	}

	if (OutParameters.PackagePath.IsEmpty())
	{
		OutReason = TEXT("Could not derive a content folder for the generated assets. Pass Options.DepthAssetPackagePath.");
		return false;
	}

	return true;
}

} // namespace UE::MetaHuman::DepthGeneratorTool::Private

UMetaHumanGenerateDepthAsyncResult* UMetaHumanDepthGeneratorTools::GenerateFootageDepth(
	UFootageCaptureData* CaptureData,
	UCameraCalibration* CameraCalibration,
	bool bReplaceExistingDepth,
	FMetaHumanDepthGenerationOptions Options)
{
	using namespace UE::MetaHuman;
	using namespace UE::MetaHuman::DepthGeneratorTool::Private;

	check(IsInGameThread());

	UMetaHumanGenerateDepthAsyncResult* Result = NewObject<UMetaHumanGenerateDepthAsyncResult>();

	// Completes the call before any work is dispatched. Used by the validation gate below so that every
	// early rejection still resolves the tool call exactly once.
	auto FailImmediately = [Result](const TCHAR* InLabel, const FString& InDetail)
	{
		Result->Start();
		Result->SetError(MakeFailure(InLabel, InDetail));
		Result->Finish();
		return Result;
	};

	if (!IsValid(CaptureData))
	{
		return FailImmediately(TEXT("InvalidCaptureData"), TEXT("No capture asset was supplied. Pass the UFootageCaptureData asset to generate depth for."));
	}

	// Footage shape first: this is the cheapest permanent failure, and it is what the user must fix.
	if (TValueOrError<void, DepthGeneration::FDepthGenerationError> FootageValidation = DepthGeneration::ValidateFootage(CaptureData);
		FootageValidation.HasError())
	{
		Result->Start();
		Result->SetError(MakeFailure(FootageValidation.GetError()));
		Result->Finish();
		return Result;
	}

	// REQUIRED: the service would silently fall back to the capture's own calibration if this were left
	// null, but the tool insists on an explicit choice - the correct calibration depends on how the rig was
	// physically calibrated, which no amount of inspecting the capture can establish.
	if (!IsValid(CameraCalibration))
	{
		return FailImmediately(TEXT("CalibrationMissing"),
			TEXT("CameraCalibration is required and was not supplied. Ask the user which camera calibration asset to use and pass the one they name; the correct choice depends on how the rig was physically calibrated and cannot be inferred, so do not choose one yourself."));
	}

	if (!CaptureData->DepthSequences.IsEmpty() && !bReplaceExistingDepth)
	{
		return FailImmediately(TEXT("DepthAlreadyExists"),
			FString::Printf(TEXT("The capture '%s' already has depth. Nothing was written. Confirm with the user that the existing depth may be superseded, then call again with bReplaceExistingDepth set to true; the existing assets are kept and only this capture's references change."), *CaptureData->GetName()));
	}

	FString InvalidReason;
	if (!IsDistanceRangeValid(Options, InvalidReason))
	{
		return FailImmediately(TEXT("InvalidOptions"), InvalidReason);
	}

	if (!AreOutputPathsValid(Options, InvalidReason))
	{
		return FailImmediately(TEXT("InvalidOutputPath"), InvalidReason);
	}

	DepthGeneration::FDepthGenerationParameters Parameters;
	if (!TryDeriveOutputPaths(CaptureData, Options, Parameters, InvalidReason))
	{
		return FailImmediately(TEXT("InvalidOutputPath"), InvalidReason);
	}

	Parameters.ReferenceCameraCalibration = CameraCalibration;
	Parameters.MinDistance = Options.MinDistanceCm;
	Parameters.MaxDistance = Options.MaxDistanceCm;
	Parameters.DepthPrecision = Options.DepthPrecision;
	Parameters.DepthResolution = Options.DepthResolution;
	Parameters.bCompressDepthFiles = Options.bCompressDepthFiles;
	Parameters.bAutoSaveAssets = Options.bSaveAssets;

	const FSoftObjectPath CapturePath(CaptureData);
	if (!TryBeginGeneration(CapturePath))
	{
		return FailImmediately(TEXT("GenerationInProgress"),
			FString::Printf(TEXT("Depth generation is already running for the capture '%s'. Nothing was started. Wait for the pending call to resolve rather than dispatching again."), *CaptureData->GetName()));
	}

	// Reported in the result so the user can be told which calibration the capture no longer references.
	// Derived purely from the capture's own references: the supplied CameraCalibration never influences it,
	// because that asset is only a source to derive from and is never assigned to the capture.
	const FString PreviousCalibrationPath = CaptureData->CameraCalibrations.IsEmpty() || !IsValid(CaptureData->CameraCalibrations[0])
		? FString()
		: CaptureData->CameraCalibrations[0]->GetPathName();

	// Read here rather than in the worker: the toast and its messages are built from the capture's name,
	// and UObject access belongs on the game thread even when the accessor looks harmless.
	const FString CaptureName = CaptureData->GetName();

	Result->Start();

	FMetaHumanToolsetNotifier::FButtonInfo ButtonInfo = 
	{
		.Text = LOCTEXT("DepthGeneratingCancel", "Cancel Process"), 
		.Delegate = FSimpleDelegate::CreateUObject(Result, &UMetaHumanGenerateDepthAsyncResult::RequestCancel)
	};

	FMetaHumanToolsetNotifier::FFormatConfig FormatConfig;
	FormatConfig.StartingSubText = LOCTEXT("DepthStarting", "Starting...");
	FormatConfig.ProgressRatioFormat = LOCTEXT("DepthProgressRatioFmt", "Processed {0} / {1} frames...");
	FormatConfig.ProgressFormat = LOCTEXT("DepthProgressFmt", "Processed {0} frames...");
	FormatConfig.ElapsedFormat = LOCTEXT("DepthElapsedFmt", "{0} frames in {1}s.");
	FormatConfig.AbandonedText = LOCTEXT("DepthAbandoned", "Depth generation ended without reporting a result.");

	// Only opened once the validation gate has passed. The rejections above resolve instantly, and a toast
	// that appears and disappears in the same frame is noise rather than feedback; they are reported to the
	// user through the tool call's own error instead.
	TSharedRef<FMetaHumanToolsetNotifier> Notifier = FMetaHumanToolsetNotifier::Attach(
		FText::Format(LOCTEXT("DepthGeneratingFmt", "Generating depth for {0}"), FText::FromString(CaptureName)), MoveTemp(ButtonInfo), FormatConfig);

	// Keep the capture and its calibration alive across the async gap; the tool holds the only guaranteed
	// reference for the duration of the call. These are released when the worker lambda is destroyed, so
	// their root removal happens off the game thread - that is safe, and deliberately not "corrected" by
	// hopping the release back to the game thread.
	TStrongObjectPtr<UFootageCaptureData> CaptureRoot(CaptureData);
	TStrongObjectPtr<UCameraCalibration> CalibrationRoot(Parameters.ReferenceCameraCalibration);

	Async(EAsyncExecution::ThreadPool,
		[Result, Notifier, CaptureRoot = MoveTemp(CaptureRoot), CalibrationRoot = MoveTemp(CalibrationRoot), Parameters, CapturePath, CaptureName, PreviousCalibrationPath, bSaveAssets = Options.bSaveAssets]()
		{
			// Released here rather than in the game-thread tail below: generation is over once this
			// scope ends, and the tail only reports. Doing it here also means the capture cannot stay
			// locked forever if the tail is dropped during editor shutdown.
			ON_SCOPE_EXIT
			{
				EndGeneration(CapturePath);
				Result->Finish();
			};

			DepthGeneration::FDepthGenerationCallbacks Callbacks;

			// Both callbacks are raised on this worker, not the game thread. They are safe to wire
			// straight to the notifier because it marshals to the game thread itself and throttles
			// before doing so - which is why OnProgress can be left connected for every frame.
			Callbacks.OnInitialized = [Notifier](const DepthGeneration::FDepthGenerationInitInfo& InInitInfo)
			{
				Notifier->SetTotal(static_cast<float>(InInitInfo.TotalFrameCount));
			};

			Callbacks.OnProgress = [Notifier](int32 InCompletedFrameCount)
			{
				Notifier->UpdateProgress(static_cast<float>(InCompletedFrameCount));
			};

			// Wired so the pipeline stops promptly if a cancellation token is ever installed on the
			// result; polling it is harmless. An aborted pipeline surfaces as [Canceled] naming the abort.
			Callbacks.ShouldCancel = [Result]()
			{
				return Result->IsCanceled() || Result->IsCancelRequested();
			};

			// Safe off the game thread: the service marshals asset creation to the game thread itself.
			TValueOrError<DepthGeneration::FDepthGenerationResult, DepthGeneration::FDepthGenerationError> GenerationResult =
				DepthGeneration::GenerateDepth(CaptureRoot.Get(), Parameters, Callbacks);

			// The base class completes at most once, so the SetError and SetValue paths below
			// cannot both resolve the call even if a completion arrives from elsewhere.
			if (GenerationResult.HasError())
			{
				const DepthGeneration::FDepthGenerationError& Error = GenerationResult.GetError();

				// The toast shows the service's plain message; the bracketed classification exists to tell
				// the model how to react and means nothing to someone reading a popup.
				Notifier->FinishFailure(FText::Format(
					LOCTEXT("DepthFailedFmt", "Depth generation failed for {0}: {1}"),
					FText::FromString(CaptureName),
					FText::FromString(Error.Message)));

				Result->SetError(MakeFailure(Error));
				return;
			}

			const DepthGeneration::FDepthGenerationResult& Generated = GenerationResult.GetValue();

			// The pipeline's own total is authoritative, and the last progress tick may have been dropped by
			// the throttle. Reporting it here costs nothing and makes the toast's final count exact: the
			// notifier records every count it is given even when it declines to schedule a redraw for it.
			Notifier->UpdateProgress(static_cast<float>(Generated.GeneratedFrameCount));
			Notifier->FinishSuccess(FText::Format(
				LOCTEXT("DepthSucceededFmt", "Generated depth for {0}"),
				FText::FromString(CaptureName)));

			FMetaHumanDepthGenerationResult Payload;
			Payload.DepthImageSequenceAssetPath = IsValid(Generated.DepthImageSequence) ? FSoftObjectPath(Generated.DepthImageSequence->GetPathName()) : FSoftObjectPath();
			Payload.DepthCameraCalibrationAssetPath = IsValid(Generated.CameraCalibration) ? FSoftObjectPath(Generated.CameraCalibration->GetPathName()) : FSoftObjectPath();
			Payload.PreviousCameraCalibrationAssetPath = FSoftObjectPath(PreviousCalibrationPath);
			Payload.DepthFrameDirectory = Generated.DepthDirectory;
			Payload.DepthFrameCount = Generated.GeneratedFrameCount;
			Payload.bAssetsSaved = bSaveAssets;

			Result->SetValue(MoveTemp(Payload));
		});

	return Result;
}

#undef LOCTEXT_NAMESPACE
