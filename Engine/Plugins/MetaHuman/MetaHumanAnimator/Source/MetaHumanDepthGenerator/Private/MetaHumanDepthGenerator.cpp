// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGenerator.h"

#include "ImgMediaSource.h"
#include "CaptureData.h"
#include "Features/IModularFeatures.h"
#include "MetaHumanFaceTrackerInterface.h"
#include "MetaHumanDepthGenerationService.h"
#include "Widgets/MetaHumanGenerateDepthWindowOptions.h"
#include "Widgets/SMetaHumanGenerateDepthWindow.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "Templates/ValueOrError.h"
#include "UObject/StrongObjectPtr.h"
#include "Internationalization/Text.h"
#include "Misc/FeedbackContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanDepthGenerator)

#define LOCTEXT_NAMESPACE "MetaHumanDepthGenerator"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanDepthGeneration, Log, All);

namespace UE::MetaHuman::Private
{

static void ShowErrorMessageDialog(const FString& InMessage)
{
	FTextBuilder TextBuilder;
	TextBuilder.AppendLineFormat(
		LOCTEXT("FailedDepthGeneration", "Depth generation process has failed to complete.\n\nReason: {0}"), FText::FromString(InMessage));

	FMessageDialog::Open(EAppMsgCategory::Error, EAppMsgType::Ok, TextBuilder.ToText());
	UE_LOGF(LogMetaHumanDepthGeneration, Error, "%ls", *InMessage);
}

static void ShowSuccessMessageDialog()
{
	FTextBuilder TextBuilder;
	TextBuilder.AppendLine(LOCTEXT("SuccessfullDepthGeneration", "Depth process has completed successfully."));
	FMessageDialog::Open(EAppMsgCategory::Success, EAppMsgType::Ok, TextBuilder.ToText());
}

} // namespace UE::MetaHuman::Private

bool UMetaHumanDepthGenerator::Process(UFootageCaptureData* InFootageCaptureData)
{
	using namespace UE::MetaHuman::DepthGeneration;
	using namespace UE::MetaHuman::Private;

	TValueOrError<void, FDepthGenerationError> Validation = ValidateFootage(InFootageCaptureData);
	if (Validation.HasError())
	{
		ShowErrorMessageDialog(Validation.GetError().Message);
		return false;
	}

	TSharedRef<SMetaHumanGenerateDepthWindow> GenerateDepthWindow =
		SNew(SMetaHumanGenerateDepthWindow)
		.CaptureData(InFootageCaptureData);

	TOptional<TStrongObjectPtr<UMetaHumanGenerateDepthWindowOptions>> OptionsOpt = GenerateDepthWindow->ShowModal();
	if (!OptionsOpt.IsSet())
	{
		return false;
	}

	TStrongObjectPtr<UMetaHumanGenerateDepthWindowOptions> Options = MoveTemp(OptionsOpt.GetValue());
	return Process(InFootageCaptureData, Options.Get());
}

bool UMetaHumanDepthGenerator::Process(UFootageCaptureData* InFootageCaptureData, UMetaHumanGenerateDepthWindowOptions* InOptions)
{
	using namespace UE::MetaHuman::DepthGeneration;
	using namespace UE::MetaHuman::Private;

	check(IsInGameThread());

	FDepthGenerationParameters Parameters;
	Parameters.ReferenceCameraCalibration = InOptions ? InOptions->ReferenceCameraCalibration.Get() : nullptr;
	Parameters.PackagePath = InOptions ? InOptions->PackagePath.Path : FString();
	Parameters.DepthAssetName = InOptions ? InOptions->AssetName : FString();
	Parameters.ImageSequenceRootPath = InOptions ? InOptions->ImageSequenceRootPath.Path : FString();
	if (InOptions)
	{
		Parameters.MinDistance = InOptions->MinDistance;
		Parameters.MaxDistance = InOptions->MaxDistance;
		Parameters.DepthPrecision = InOptions->DepthPrecision;
		Parameters.DepthResolution = InOptions->DepthResolution;
		Parameters.bExcludeDepthFilesFromImport = InOptions->bShouldExcludeDepthFilesFromImport;
		Parameters.bCompressDepthFiles = InOptions->bShouldCompressDepthFiles;
		Parameters.bAutoSaveAssets = InOptions->bAutoSaveAssets;
	}

	// Created when the pipeline publishes its workload, so the dialog is sized correctly from the first
	// frame instead of being rebuilt mid-run.
	TUniquePtr<FScopedSlowTask> ProgressTask;

	FDepthGenerationCallbacks Callbacks;
	Callbacks.OnInitialized = [&ProgressTask](const FDepthGenerationInitInfo& InInitInfo)
	{
		ProgressTask = MakeUnique<FScopedSlowTask>(InInitInfo.TotalFrameCount, LOCTEXT("Generating_Depth", "Generating Depth..."));
		ProgressTask->MakeDialog(true);
	};

	Callbacks.OnProgress = [&ProgressTask](int32 InCompletedFrameCount)
	{
		if (ProgressTask)
		{
			ProgressTask->EnterProgressFrame(1.0f);
		}
	};

	Callbacks.ShouldCancel = [&ProgressTask]()
	{
		return ProgressTask && ProgressTask->ShouldCancel();
	};

	TValueOrError<FDepthGenerationResult, FDepthGenerationError> Result = GenerateDepth(InFootageCaptureData, Parameters, Callbacks);
	if (Result.HasError())
	{
		ShowErrorMessageDialog(Result.GetError().Message);
		return false;
	}

	ShowSuccessMessageDialog();
	return true;
}

#undef LOCTEXT_NAMESPACE
