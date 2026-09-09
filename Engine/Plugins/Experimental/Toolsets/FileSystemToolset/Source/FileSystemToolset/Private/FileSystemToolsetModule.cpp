// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileSystemToolset.h"
#include "FileSystemToolsetAsync.h"
#include "FileSystemToolsetUtils.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FFileSystemToolsetModule : public IModuleInterface
{
public:
	virtual bool SupportsDynamicReloading() override { return false; }

	virtual void StartupModule() override
	{
		UE::FileSystemToolset::Private::InitializeTrackedAsyncWork();
		UE::FileSystemToolset::Private::InitializeDownloadHttpClient();
		UToolsetRegistry::RegisterToolsetClass(UFileSystemToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UFileSystemToolset::StaticClass());
		UE::FileSystemToolset::Private::ShutdownDownloadHttpClient();
		UE::FileSystemToolset::Private::ShutdownTrackedAsyncWork();
	}
};

IMPLEMENT_MODULE(FFileSystemToolsetModule, FileSystemToolset)
