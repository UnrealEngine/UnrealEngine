// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

namespace UE::DerivedData::Private
{

class FNetworkCacheStoresModule final : public IModuleInterface
{
public:
	void StartupModule() final
	{
		FModuleManager& ModuleManager = FModuleManager::Get();

		// Required to guarantee that DesktopPlatform shuts down after the network cache stores.
		// Without this, waiting for active cache requests on shutdown can fail to reauthenticate.
		ModuleManager.LoadModuleChecked("DesktopPlatform");

		// Required to guarantee that SSL shuts down after the network cache stores.
		// Without this, waiting for active cache requests on shutdown can crash when accessing SSL.
		ModuleManager.LoadModuleChecked("SSL");
	}
};

} // UE::DerivedData::Private

IMPLEMENT_MODULE(UE::DerivedData::Private::FNetworkCacheStoresModule, NetworkCacheStores);
