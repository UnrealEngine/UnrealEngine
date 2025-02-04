// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerEditorModule.h"

#include "Features/IModularFeatures.h"
#include "UI/LiveLinkHubCaptureManagerMode.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UI/TakeThumbnailRenderer.h"
#include "UI/TakeVirtualAsset.h"



IMPLEMENT_MODULE(FCaptureManagerEditorModule, CaptureManagerEditor)


void FCaptureManagerEditorModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(ILiveLinkHubApplicationModeFactory::ModularFeatureName, this);
	UThumbnailManager::Get().RegisterCustomRenderer(UTakeVirtualAsset::StaticClass(), UTakeThumbnailRenderer::StaticClass());
}

void FCaptureManagerEditorModule::ShutdownModule()
{
	if (UObjectInitialized())
	{
		UThumbnailManager::Get().UnregisterCustomRenderer(UTakeThumbnailRenderer::StaticClass());
	}
}

/** Instantiate an application mode so LiveLinkHub can register it and display it in its Layout Selector. */
TSharedRef<FLiveLinkHubApplicationMode> FCaptureManagerEditorModule::CreateApplicationMode(TSharedPtr<FWorkflowCentricApplication> InApp)
{
	return MakeShared<FLiveLinkHubCaptureManagerMode>(InApp);
}