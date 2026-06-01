// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreOnDemandHudPanel.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

namespace UE::IoStore
{

class FIoStoreOnDemandDebugModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE_LOGF(LogIoStoreOnDemand, Log, "Initializing 'IoStoreOnDemandDebug'");
		HudPanel = MakeUnique<FIoStoreOnDemandHudPanel>();
	}

	virtual void ShutdownModule() override
	{
		HudPanel.Reset();
	}

private:
	TUniquePtr<FIoStoreOnDemandHudPanel> HudPanel;
};

} // namespace UE::IoStore

IMPLEMENT_MODULE(UE::IoStore::FIoStoreOnDemandDebugModule, IoStoreOnDemandDebug)
