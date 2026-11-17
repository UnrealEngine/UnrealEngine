// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "UObject/UObjectBase.h"

#include "ArtifactDownloadManagerCommon.h"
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
			// Scheme, host and port only: the rest may hold a secret.
			UE_LOGF(LogArtifactDownloadManager, Log, "Hosted content service: %ls.", *UE::ArtifactDownloadManager::GetUrlOriginForLog(Url));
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
