// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerEditorModule.h"

#include "Features/IModularFeatures.h"
#include "LiveLinkHubApplicationBase.h"
#include "UI/LiveLinkHubCaptureManagerMode.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UI/TakeThumbnailRenderer.h"
#include "UI/TakeVirtualAsset.h"

#include "Styling/SlateStyleRegistry.h"
#include "UI/Style/CaptureManagerTabStyle.h"
#include "UI/IngestJobSettingsCustomization.h"

#include "IngestManagement/UIngestJobSettings.h"
#include "Modules/ModuleManager.h"


IMPLEMENT_MODULE(FCaptureManagerEditorModule, CaptureManagerEditor)

void FCaptureManagerEditorModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(ILiveLinkHubApplicationModeFactory::ModularFeatureName, this);
	UThumbnailManager::Get().RegisterCustomRenderer(UTakeVirtualAsset::StaticClass(), UTakeThumbnailRenderer::StaticClass());

	FSlateStyleRegistry::RegisterSlateStyle(FCaptureManagerTabStyle::Get());

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyEditorModule.RegisterCustomClassLayout(
		UIngestJobSettingsBase::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FIngestJobSettingsCustomization::MakeInstance)
	);

	FCaptureManagerTabStyle::ReloadTextures();
}

void FCaptureManagerEditorModule::ShutdownModule()
{
	if (UObjectInitialized())
	{
		UThumbnailManager::Get().UnregisterCustomRenderer(UTakeThumbnailRenderer::StaticClass());
	}

	FSlateStyleRegistry::UnRegisterSlateStyle(FCaptureManagerTabStyle::Get());

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyEditorModule.UnregisterCustomClassLayout(UIngestJobSettingsBase::StaticClass()->GetFName());
}

/** Instantiate an application mode so LiveLinkHub can register it and display it in its Layout Selector. */
TSharedRef<FLiveLinkHubApplicationMode> FCaptureManagerEditorModule::CreateLiveLinkHubAppMode(TSharedPtr<FLiveLinkHubApplicationBase> InApp)
{
	return MakeShared<FLiveLinkHubCaptureManagerMode>(InApp);
}
