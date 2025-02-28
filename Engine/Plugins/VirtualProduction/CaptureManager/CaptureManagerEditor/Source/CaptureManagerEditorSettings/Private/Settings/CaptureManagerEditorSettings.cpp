// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerEditorSettings.h"
#include "Settings/CaptureManagerEditorTemplateTokens.h"
#include "Misc/Paths.h"

#include "ContentBrowserModule.h"
#include "ContentBrowserItemPath.h"
#include "IContentBrowserSingleton.h"

#include "LiveLinkHubExportServerModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureManagerEditorSettings)

namespace UE::CaptureManager::Private
{
constexpr FStringView DefaultUploadDirectory = TEXTVIEW("CaptureManager/Upload/{project}/{device}/{slate}");
constexpr FStringView DefaultImportDirectory = TEXTVIEW("CaptureManager/Imports/{device}/{slate}_{take}");

constexpr FStringView DefaultCaptureDataAssetName = TEXTVIEW("CD_{slate}_{take}");

constexpr FStringView DefaultImageSequenceAssetName = TEXTVIEW("IS_V_{user_id}_{slate}_{take}");
constexpr FStringView DefaultDepthSequenceAssetName = TEXTVIEW("IS_D_{user_id}_{slate}_{take}");
constexpr FStringView DefaultAudioAssetName = TEXTVIEW("SW_{user_id}_{slate}_{take}");
constexpr FStringView DefaultCalibAssetName = TEXTVIEW("CC_{slate}_{take}");
constexpr FStringView DefaultLensFileAssetName = TEXTVIEW("LF_{camera_id}_{slate}_{take}");
}

void UCaptureManagerEditorSettings::Initialize()
{
	FLiveLinkHubExportServerModule& LiveLinkHubExportServerModule =
		FModuleManager::LoadModuleChecked<FLiveLinkHubExportServerModule>("LiveLinkHubExportServer");

	if (bEnableIngestServer)
	{
		bool bResult = LiveLinkHubExportServerModule.StartExportServer(IngestServerPort);

		if (!bResult)
		{
			bEnableIngestServer = !bEnableIngestServer;
		}
	}
	
	InitializeValuesIfNotSet();

	GeneralNamingTokens = NewObject<UCaptureManagerIngestNamingTokens>(this, UCaptureManagerIngestNamingTokens::StaticClass());
	GeneralNamingTokens->CreateDefaultTokens();

	VideoNamingTokens = NewObject<UCaptureManagerVideoNamingTokens>(this, UCaptureManagerVideoNamingTokens::StaticClass());
	VideoNamingTokens->CreateDefaultTokens();

	AudioNamingTokens = NewObject<UCaptureManagerAudioNamingTokens>(this, UCaptureManagerAudioNamingTokens::StaticClass());
	AudioNamingTokens->CreateDefaultTokens();

	CalibrationNamingTokens = NewObject<UCaptureManagerCalibrationNamingTokens>(this, UCaptureManagerCalibrationNamingTokens::StaticClass());
	CalibrationNamingTokens->CreateDefaultTokens();

	LensFileNamingTokens = NewObject<UCaptureManagerLensFileNamingTokens>(this, UCaptureManagerLensFileNamingTokens::StaticClass());
	LensFileNamingTokens->CreateDefaultTokens();
}

TObjectPtr<const UCaptureManagerIngestNamingTokens> UCaptureManagerEditorSettings::GetGeneralNamingTokens() const
{
	return GeneralNamingTokens;
}

TObjectPtr<const UCaptureManagerVideoNamingTokens> UCaptureManagerEditorSettings::GetVideoNamingTokens() const
{
	return VideoNamingTokens;
}

TObjectPtr<const UCaptureManagerAudioNamingTokens> UCaptureManagerEditorSettings::GetAudioNamingTokens() const
{
	return AudioNamingTokens;
}

TObjectPtr<const UCaptureManagerCalibrationNamingTokens> UCaptureManagerEditorSettings::GetCalibrationNamingTokens() const
{
	return CalibrationNamingTokens;
}

TObjectPtr<const UCaptureManagerLensFileNamingTokens> UCaptureManagerEditorSettings::GetLensFileNamingTokens() const
{
	return LensFileNamingTokens;
}

void UCaptureManagerEditorSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	InitializeValuesIfNotSet();

	if (GET_MEMBER_NAME_CHECKED(UCaptureManagerEditorSettings, bEnableIngestServer) == InPropertyChangedEvent.GetPropertyName())
	{
		FLiveLinkHubExportServerModule& LiveLinkHubExportServerModule =
			FModuleManager::LoadModuleChecked<FLiveLinkHubExportServerModule>("LiveLinkHubExportServer");

		bool bResult = true;
		if (bEnableIngestServer)
		{
			bResult = LiveLinkHubExportServerModule.StartExportServer(IngestServerPort);
		}
		else
		{
			bResult = LiveLinkHubExportServerModule.StopExportServer();
		}

		if (!bResult)
		{
			bEnableIngestServer = !bEnableIngestServer;
		}
	}
}

void UCaptureManagerEditorSettings::ResetImportDirectory()
{
	using namespace UE::CaptureManager;

	static const FString DefaultRelativePath = TEXT("/Game/");
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	// Default asset creation path is usually the root project folder
	FString BaseIngestStorage =
		ContentBrowserModule.Get().GetInitialPathToSaveAsset(FContentBrowserItemPath(DefaultRelativePath, EContentBrowserPathType::Internal)).GetInternalPathString();
	ImportDirectory.Path = FPaths::Combine(BaseIngestStorage, Private::DefaultImportDirectory);
}

void UCaptureManagerEditorSettings::InitializeValuesIfNotSet()
{
	using namespace UE::CaptureManager;

	if (UploadDirectory.Path.IsEmpty())
	{
		UploadDirectory.Path = FPaths::Combine(FPlatformProcess::UserTempDir(), Private::DefaultUploadDirectory);
	}

	if (ImportDirectory.Path.IsEmpty())
	{
		ResetImportDirectory();
	}

	if (CaptureDataAssetName.IsEmpty())
	{
		CaptureDataAssetName = Private::DefaultCaptureDataAssetName;
	}

	if (ImageSequenceAssetName.IsEmpty())
	{
		ImageSequenceAssetName = Private::DefaultImageSequenceAssetName;
	}

	if (DepthSequenceAssetName.IsEmpty())
	{
		DepthSequenceAssetName = Private::DefaultDepthSequenceAssetName;
	}

	if (SoundwaveAssetName.IsEmpty())
	{
		SoundwaveAssetName = Private::DefaultAudioAssetName;
	}

	if (CalibrationAssetName.IsEmpty())
	{
		CalibrationAssetName = Private::DefaultCalibAssetName;
	}

	if (LensFileAssetName.IsEmpty())
	{
		LensFileAssetName = Private::DefaultLensFileAssetName;
	}
}
