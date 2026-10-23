// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/IPlatformFileModule.h"
#include "HAL/PlatformFileManager.h"
#include "IPlatformFilePak.h"
#include "IoStorePlatformFile.h"
#include "Modules/ModuleManager.h"

/**
 * Module for the pak file
 */
class FPakFileModule : public IPlatformFileModule
{
public:
	virtual IPlatformFile* GetPlatformFile() override
	{
		check(Singleton.IsValid());
		return Singleton.Get();
	}

	virtual void StartupModule() override
	{
		if (ShouldUseIoStorePlatformFile())
		{
			UE_LOGF(LogPakFile, Display, "Enabling I/O store platform file, found I/O store containers and no .pak files");
			Singleton = MakeIoStorePlatformFile();
		}
		else
		{
			Singleton = MakeUnique<FDefaultPakPlatformFile>();
		}
		FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("RSA"));
	}

	virtual void ShutdownModule() override
	{
		// remove ourselves from the platform file chain (there can be late writes after the shutdown).
		if (Singleton.IsValid())
		{
			if (FPlatformFileManager::Get().FindPlatformFile(Singleton.Get()->GetName()))
			{
				FPlatformFileManager::Get().RemovePlatformFile(Singleton.Get());
			}
		}

		Singleton.Reset();
	}

	TUniquePtr<IPlatformFile> Singleton;
};

IMPLEMENT_MODULE(FPakFileModule, PakFile);
