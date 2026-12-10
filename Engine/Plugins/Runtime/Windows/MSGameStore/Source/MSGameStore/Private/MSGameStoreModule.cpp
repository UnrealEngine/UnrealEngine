// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MSGameStoreModule.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMisc.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"


class FMSGameStoreModule : public IMSGameStoreModule
{
public:

	virtual bool IsPackaged() const override
	{
		return FPlatformMisc::IsPackagedProcess();
	}

	virtual IPlatformChunkInstall* GetChunkInstaller() const override
	{
		if (!IsPackaged())
		{
			return nullptr;
		}

		IPlatformChunkInstallModule* PlatformChunkInstallModule = FModuleManager::LoadModulePtr<IPlatformChunkInstallModule>(TEXT("GDKPackageChunkInstall"));
		if (PlatformChunkInstallModule == nullptr)
		{
			return nullptr;
		}

		return PlatformChunkInstallModule->GetPlatformChunkInstall();
	}
};

IMPLEMENT_MODULE(FMSGameStoreModule, MSGameStore);
