// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "UObject/UObjectBase.h"

#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderLog.h"
#include "ArtifactDownloaderSettings.h"

DEFINE_LOG_CATEGORY(LogArtifactDownloader);

class FArtifactDownloaderModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE_LOGF(LogArtifactDownloader, Log, "ArtifactDownloader module loaded.");

		FString Url;
		if (GetDefault<UArtifactDownloaderSettings>()->GetServiceUrl(Url))
		{
			// Scheme, host and port only: the rest may hold a secret.
			UE_LOGF(LogArtifactDownloader, Log, "Hosted content service: %ls.", *UE::ArtifactDownloader::GetUrlOriginForLog(Url));
		}

#if !UE_BUILD_SHIPPING
		UArtifactDownloaderSettings::UpdateSettingsPage(true);
#endif
	}

	virtual void ShutdownModule() override
	{
#if !UE_BUILD_SHIPPING
		if (UObjectInitialized())
		{
			UArtifactDownloaderSettings::UpdateSettingsPage(false);
		}
#endif
	}
};

IMPLEMENT_MODULE(FArtifactDownloaderModule, ArtifactDownloader)
