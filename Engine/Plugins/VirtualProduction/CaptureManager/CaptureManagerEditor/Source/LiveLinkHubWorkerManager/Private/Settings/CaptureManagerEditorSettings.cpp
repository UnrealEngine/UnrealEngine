// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerEditorSettings.h"
#include "Misc/Paths.h"

#include "ContentBrowserModule.h"
#include "ContentBrowserItemPath.h"
#include "IContentBrowserSingleton.h"

#include "LiveLinkHubExportServerModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureManagerEditorSettings)

namespace UE::CaptureManager::Private
{
constexpr FStringView DefaultUploadDirectory = TEXTVIEW("CaptureManagerUpload"); 
constexpr FStringView DefaultImportDirectory = TEXTVIEW("CaptureManagerImports");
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
}
