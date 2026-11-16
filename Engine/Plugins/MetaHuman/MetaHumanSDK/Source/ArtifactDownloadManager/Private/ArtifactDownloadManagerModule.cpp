// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/GenericPlatformHttp.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectBase.h"

#include "ArtifactDownloadManagerLog.h"
#include "ArtifactDownloadManagerSettings.h"

DEFINE_LOG_CATEGORY(LogArtifactDownloadManager);

class FArtifactDownloadManagerModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "ArtifactDownloadManager module loaded.");

		FString Url;
		if (GetDefault<UArtifactDownloadManagerSettings>()->GetServiceUrl(Url))
		{
			// Server only, a path may hold a secret.
			UE_LOGF(LogArtifactDownloadManager, Log, "Hosted content service: %ls.", *FGenericPlatformHttp::GetUrlBase(Url));
		}

#if !UE_BUILD_SHIPPING
		UArtifactDownloadManagerSettings::UpdateSettingsPage(true);
#endif
	}

	virtual void ShutdownModule() override
	{
#if !UE_BUILD_SHIPPING
		if (UObjectInitialized())
		{
			UArtifactDownloadManagerSettings::UpdateSettingsPage(false);
		}
#endif
	}
};

IMPLEMENT_MODULE(FArtifactDownloadManagerModule, ArtifactDownloadManager)
