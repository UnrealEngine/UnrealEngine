// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationGenerator.h"

#include "ImageSequenceUtils.h"
#include "ImgMediaSource.h"

#include "Async/Async.h"

#include "IAssetTools.h"
#include "AssetToolsModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "FileHelpers.h"

#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "OutputLogModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCalibrationGenerator)

#define LOCTEXT_NAMESPACE "MetaHumanCalibrationGenerator"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanCalibrationGenerator, Log, All);

namespace UE::MetaHuman::Private
{

class FCalibrationNotificationManager : public TSharedFromThis<FCalibrationNotificationManager>
{
public:

	void NotificationOnBegin(const FText& InInfoText)
	{
		if (IsInGameThread())
		{
			NotificationOnBegin_GameThread(InInfoText);
		}
		else
		{
			ExecuteOnGameThread(TEXT("CalibrationNotificationOnBegin"), [This = AsShared(), InInfoText]()
								{
									This->NotificationOnBegin_GameThread(InInfoText);
								});
		}
	}

	void NotificationOnEnd(bool bIsSuccess)
	{
		if (IsInGameThread())
		{
			NotificationOnEnd_GameThread(bIsSuccess);
		}
		else
		{
			ExecuteOnGameThread(TEXT("CalibrationNotificationOnEnd"), [This = AsShared(), bIsSuccess]()
								{
									This->NotificationOnEnd_GameThread(bIsSuccess);
								});
		}
	}

private:

	void NotificationOnBegin_GameThread(const FText& InInfoText)
	{
		FNotificationInfo Info(InInfoText);
		Info.bFireAndForget = false;
		Info.ExpireDuration = 1.0f;

		FScopeLock Lock(&Mutex);
		checkf(!CurrentNotification.IsValid(), TEXT("Missing NotificationOnEnd call"));

		CurrentNotification = FSlateNotificationManager::Get().AddNotification(Info);
		if (CurrentNotification)
		{
			CurrentNotification->SetCompletionState(SNotificationItem::CS_Pending);
		}
	}

	void NotificationOnEnd_GameThread(bool bIsSuccess)
	{
		FScopeLock Lock(&Mutex);
		checkf(CurrentNotification.IsValid(), TEXT("Missing NotificationOnBegin call"));

		if (!bIsSuccess)
		{
			CurrentNotification->SetHyperlink(FSimpleDelegate::CreateLambda([]()
											  {
												  FOutputLogModule& OutputLogModule = FModuleManager::Get().LoadModuleChecked<FOutputLogModule>("OutputLog");
												  OutputLogModule.FocusOutputLog();
											  }), LOCTEXT("CalibrationOpenLog", "Open Output Log"));

			CurrentNotification->SetExpireDuration(5.0f);
			CurrentNotification->SetCompletionState(SNotificationItem::CS_Fail);
		}
		else
		{
			CurrentNotification->SetCompletionState(SNotificationItem::CS_Success);
		}

		CurrentNotification->ExpireAndFadeout();
		CurrentNotification = nullptr;
	}

	FCriticalSection Mutex;
	TSharedPtr<SNotificationItem> CurrentNotification;
};

UCameraCalibration* CreateCameraCalibrationAsset(const FString& InTargetPackagePath, const FString& InDesiredAssetName)
{
	IAssetRegistry& AssetRegistry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();

	FString AssetName = InDesiredAssetName;
	FString ObjectPathToCheck = InTargetPackagePath / (AssetName + FString(TEXT(".")) + AssetName);
	FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(ObjectPathToCheck));

	int32 Counter = 1;
	while (AssetData.IsValid())
	{
		AssetName = InDesiredAssetName + TEXT("_") + FString::FromInt(Counter++);
		ObjectPathToCheck = InTargetPackagePath / (AssetName + FString(TEXT(".")) + AssetName);
		AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(ObjectPathToCheck));
	}

	return Cast<UCameraCalibration>(AssetTools.CreateAsset(AssetName, InTargetPackagePath, UCameraCalibration::StaticClass(), nullptr));
}

void SaveCalibrationProcessCreatedAssets(const FString& InAssetPath)
{
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	IAssetRegistry& AssetRegistry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

	TArray<FAssetData> AssetsData;
	AssetRegistry.GetAssetsByPath(FName{ *InAssetPath }, AssetsData, true, false);

	if (AssetsData.IsEmpty())
	{
		return;
	}

	TArray<UPackage*> Packages;
	for (const FAssetData& AssetData : AssetsData)
	{
		UPackage* Package = AssetData.GetAsset()->GetPackage();
		if (!Packages.Contains(Package))
		{
			Packages.Add(Package);
		}
	}

	UEditorLoadingAndSavingUtils::SavePackages(Packages, true);
}

void CreateCalibrationAsset_GameThread(TStrongObjectPtr<const UMetaHumanCalibrationGenerator> InOwner,
									   TStrongObjectPtr<const UMetaHumanCalibrationGeneratorOptions> InOptions,
									   TArray<FCameraCalibration> InCameraCalibrations,
									   TSharedPtr<FCalibrationNotificationManager> InNotificationManager,
									   TStrongObjectPtr<UFootageCaptureData> OutCaptureData)
{
	TObjectPtr<UCameraCalibration> CalibrationAsset =
		UE::MetaHuman::Private::CreateCameraCalibrationAsset(InOptions->PackagePath.Path, InOptions->AssetName);
	CalibrationAsset->CameraCalibrations.Reset();
	CalibrationAsset->StereoPairs.Reset();
	CalibrationAsset->ConvertFromTrackerNodeCameraModels(InCameraCalibrations, false);

	OutCaptureData->CameraCalibrations.Add(MoveTemp(CalibrationAsset));

	OutCaptureData->MarkPackageDirty();

	if (InOptions->bAutoSaveAssets)
	{
		SaveCalibrationProcessCreatedAssets(InOptions->PackagePath.Path);
	}
}

void CreateCalibrationAssetOnGameThread(TStrongObjectPtr<const UMetaHumanCalibrationGenerator> InOwner,
										TStrongObjectPtr<const UMetaHumanCalibrationGeneratorOptions> InOptions,
										TArray<FCameraCalibration> InCameraCalibrations,
										TSharedPtr<FCalibrationNotificationManager> InNotificationManager,
										TStrongObjectPtr<UFootageCaptureData> OutCaptureData)
{
	if (IsInGameThread())
	{
		CreateCalibrationAsset_GameThread(
			MoveTemp(InOwner),
			MoveTemp(InOptions),
			MoveTemp(InCameraCalibrations),
			MoveTemp(InNotificationManager),
			MoveTemp(OutCaptureData));
	}
	else
	{
		// UMetaHumanCalibrationGenerated, UFootageCaptureData and FCalibrationNotificationManager are captured here to protect their lifecycle. 
		ExecuteOnGameThread(TEXT("CalibrationAssetCreation"),
							[Owner = MoveTemp(InOwner),
							Options = MoveTemp(InOptions),
							CaptureData = MoveTemp(OutCaptureData),
							CameraCalibrations = MoveTemp(InCameraCalibrations),
							NotificationManager = MoveTemp(InNotificationManager)]() mutable
							{
								CreateCalibrationAsset_GameThread(
									MoveTemp(Owner),
									MoveTemp(Options),
									MoveTemp(CameraCalibrations),
									MoveTemp(NotificationManager),
									MoveTemp(CaptureData));
							});
	}
}
template<typename Predicate>
TPair<TArray<FString>, TArray<FString>> FilterFramePaths(UFootageCaptureData* InCaptureData, Predicate&& InPredicate)
{
	FString FirstCameraName = InCaptureData->ImageSequences[0]->GetName();
	FString SecondCameraName = InCaptureData->ImageSequences[1]->GetName();

	TArray<FString> FirstCameraImageNames;
	TArray<FString> SecondCameraImageNames;
	FImageSequenceUtils::GetImageSequenceFilesFromPath(InCaptureData->ImageSequences[0]->GetFullPath(), FirstCameraImageNames);
	FImageSequenceUtils::GetImageSequenceFilesFromPath(InCaptureData->ImageSequences[1]->GetFullPath(), SecondCameraImageNames);

	check(FirstCameraImageNames.Num() == SecondCameraImageNames.Num());
	
	TArray<FString> FirstCameraImagePaths;
	TArray<FString> SecondCameraImagePaths;
	for (int32 FrameIndex = 0; FrameIndex < FirstCameraImageNames.Num(); ++FrameIndex)
	{
		if (InPredicate(FrameIndex))
		{
			FString FirstCameraImagePath = FPaths::Combine(InCaptureData->ImageSequences[0]->GetFullPath(), FirstCameraImageNames[FrameIndex]);
			FString SecondCameraImagePath = FPaths::Combine(InCaptureData->ImageSequences[1]->GetFullPath(), SecondCameraImageNames[FrameIndex]);

			FirstCameraImagePaths.Add(MoveTemp(FirstCameraImagePath));
			SecondCameraImagePaths.Add(MoveTemp(SecondCameraImagePath));
		}
	}

	TPair<TArray<FString>, TArray<FString>> Output;
	Output.Key = MoveTemp(FirstCameraImagePaths);
	Output.Value = MoveTemp(SecondCameraImagePaths);

	check(Output.Key.Num() == Output.Value.Num());

	return Output;
}

}

UMetaHumanCalibrationGenerator::UMetaHumanCalibrationGenerator()
	: Config(nullptr)
	, StereoCalibrator(MakeShared<UE::Wrappers::FMetaHumanStereoCalibrator>())
	, PatternDetector(MakeUnique<FMetaHumanCalibrationPatternDetector>(StereoCalibrator))
{
}

bool UMetaHumanCalibrationGenerator::Init(const UMetaHumanCalibrationGeneratorConfig* InConfig)
{
	Config.Reset(InConfig);

	TValueOrError<void, FString> ConfigValidity = Config->CheckConfigValidity();

	if (ConfigValidity.HasError())
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Invalid config for stereo calibration process: %s"), *ConfigValidity.GetError());
		return false;
	}

	return StereoCalibrator->Init(Config->BoardPatternWidth, Config->BoardPatternHeight, Config->BoardSquareSize);
}

bool UMetaHumanCalibrationGenerator::ConfigureCameras(const UFootageCaptureData* InCaptureData)
{
	bCamerasConfigured = false;

	if (InCaptureData->ImageSequences.Num() != 2)
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Stereo calibration process expects 2 cameras, but found %d"), InCaptureData->ImageSequences.Num());
		return false;
	}

	const UImgMediaSource* FirstCameraImageSource = InCaptureData->ImageSequences[0];
	const UImgMediaSource* SecondCameraImageSource = InCaptureData->ImageSequences[1];

	FString FirstCameraName = FirstCameraImageSource->GetName();
	FString SecondCameraName = SecondCameraImageSource->GetName();

	FIntVector2 ImageDimensions;
	int32 NumberOfImages = 0;
	FImageSequenceUtils::GetImageSequenceInfoFromAsset(FirstCameraImageSource, ImageDimensions, NumberOfImages);

	FString FirstCameraImagePath;
	TArray<FString> FirstCameraImageNames;
	FImageSequenceUtils::GetImageSequencePathAndFilesFromAsset(FirstCameraImageSource, FirstCameraImagePath, FirstCameraImageNames);

	FString SecondCameraImagePath;
	TArray<FString> SecondCameraImageNames;
	FImageSequenceUtils::GetImageSequencePathAndFilesFromAsset(SecondCameraImageSource, SecondCameraImagePath, SecondCameraImageNames);

	if (FirstCameraImageNames.Num() != SecondCameraImageNames.Num())
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error,
			   TEXT("Number of frames for stereo camera pair is different:\n%s: %d \n%s: %d)"),
			   *FirstCameraName, FirstCameraImageNames.Num(), *SecondCameraName, SecondCameraImageNames.Num());
		return false;
	}

	UE_LOG(LogMetaHumanCalibrationGenerator, Display, TEXT("Adding %s camera with image size %dx%d"), *FirstCameraName, ImageDimensions.X, ImageDimensions.Y);
	StereoCalibrator->AddCamera(FirstCameraName, ImageDimensions.X, ImageDimensions.Y);

	UE_LOG(LogMetaHumanCalibrationGenerator, Display, TEXT("Adding %s camera with image size %dx%d"), *SecondCameraName, ImageDimensions.X, ImageDimensions.Y);
	StereoCalibrator->AddCamera(SecondCameraName, ImageDimensions.X, ImageDimensions.Y);

	bCamerasConfigured = true;
	return bCamerasConfigured;
}

bool UMetaHumanCalibrationGenerator::Process(UFootageCaptureData* InCaptureData, const UMetaHumanCalibrationGeneratorOptions* InOptions)
{
	if (!Config)
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Calibration generator is not initialized"));
		return false;
	}

	TValueOrError<void, FString> OptionsValidity = InOptions->CheckOptionsValidity();
	if (OptionsValidity.HasError())
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Invalid options for stereo calibration process: %s"), *OptionsValidity.GetError());
		return false;
	}

	if (!bCamerasConfigured)
	{
		ConfigureCameras(InCaptureData);
	}

	FString FirstCameraName = InCaptureData->ImageSequences[0]->GetName();
	FString SecondCameraName = InCaptureData->ImageSequences[1]->GetName();

	using namespace UE::MetaHuman::Private;
	TSharedPtr<FCalibrationNotificationManager> NotificationManager = MakeShared<FCalibrationNotificationManager>();
	NotificationManager->NotificationOnBegin(LOCTEXT("CalibrationDetectionInProgress", "MetaHumanCalibrationGenerator: Waiting for checkerboard pattern detection..."));

	FMetaHumanCalibrationPatternDetector::FDetectedFrames DetectedFrames = PatternDetector->GetDetectedFrames();

	if (DetectedFrames.IsEmpty())
	{
		TPair<TArray<FString>, TArray<FString>> SelectedFramePaths;
		if (!InOptions->SelectedFrames.IsEmpty())
		{
			SelectedFramePaths = FilterFramePaths(InCaptureData, [&](int32 InFrameIndex) -> bool
			{
				return InOptions->SelectedFrames.Contains(InFrameIndex);
			});
		}
		else
		{
			SelectedFramePaths = FilterFramePaths(InCaptureData, [&](int32 InFrameIndex) -> bool
			{
				return (InFrameIndex % InOptions->SampleRate) == 0;
			});
		}

		PatternDetector->DetectPatterns({ FirstCameraName, SecondCameraName }, SelectedFramePaths, InOptions->SharpnessThreshold);

		DetectedFrames = PatternDetector->GetDetectedFrames();
	}

	static constexpr int32 MinimumRequiredFrames = 3;
	bool bDetectionSuccess = !DetectedFrames.IsEmpty() && (DetectedFrames.Num() >= MinimumRequiredFrames);
	
	NotificationManager->NotificationOnEnd(bDetectionSuccess);

	if (!bDetectionSuccess)
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Not enough valid frames detected to run calibration (Minimum is %d)"), MinimumRequiredFrames);
		return false;
	}

	NotificationManager->NotificationOnBegin(LOCTEXT("CalibrationInProgress", "MetaHumanCalibrationGenerator: Waiting for calibration..."));
	TArray<FCameraCalibration> CameraCalibrations;
	double OutReprojectionError = 0.0f;
	bool bResult = StereoCalibrator->Calibrate(DetectedFrames, CameraCalibrations, OutReprojectionError);

	NotificationManager->NotificationOnEnd(bResult);

	if (!bResult)
	{
		UE_LOG(LogMetaHumanCalibrationGenerator, Error, TEXT("Failed to calibrate the footage"));
		return false;
	}

	UE_LOG(LogMetaHumanCalibrationGenerator, Display, TEXT("Successfully calibrated with reprojection error of %lf"), OutReprojectionError);

	CreateCalibrationAssetOnGameThread(TStrongObjectPtr<const UMetaHumanCalibrationGenerator>(this),
									   TStrongObjectPtr<const UMetaHumanCalibrationGeneratorOptions>(InOptions),
									   MoveTemp(CameraCalibrations),
									   MoveTemp(NotificationManager), 
									   TStrongObjectPtr<UFootageCaptureData>(InCaptureData));

	return true;
}

FMetaHumanCalibrationPatternDetector* UMetaHumanCalibrationGenerator::GetPatternDetector()
{
	return PatternDetector.Get();
}

bool UMetaHumanCalibrationGenerator::Reset(const UMetaHumanCalibrationGeneratorConfig* InConfig, const UFootageCaptureData* InCaptureData)
{
	StereoCalibrator = MakeShared<UE::Wrappers::FMetaHumanStereoCalibrator>();
	PatternDetector.Reset(new FMetaHumanCalibrationPatternDetector(StereoCalibrator));

	bool bSuccess = Init(InConfig);

	if (!bSuccess)
	{
		return false;
	}

	bSuccess = ConfigureCameras(InCaptureData);

	return bSuccess;
}

#undef LOCTEXT_NAMESPACE
