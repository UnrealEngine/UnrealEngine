// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaToolset.h"
#include "MediaToolsetInternal.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMediaToolsetModule : public IModuleInterface
{
public:
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}
	virtual void StartupModule() override
	{
		UE::MediaToolset::Private::InitializeRequests();
		UToolsetRegistry::RegisterToolsetClass(UMediaToolset::StaticClass());
	}
	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UMediaToolset::StaticClass());
		UE::MediaToolset::Private::ShutdownRequests();
	}
};
IMPLEMENT_MODULE(FMediaToolsetModule, MediaToolset)
