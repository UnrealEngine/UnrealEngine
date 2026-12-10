// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreOnDemandHudPanel.h"
#include "IoStoreOnDemandStreamingVisualizer.h"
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
#if UE_IAX_DEBUG_EVENTS_ENABLED
		StreamingVisualizer = MakeUnique<FIoStoreOnDemandStreamingVisualizer>();
#endif
	}

	virtual void ShutdownModule() override
	{
#if UE_IAX_DEBUG_EVENTS_ENABLED
		StreamingVisualizer.Reset();
#endif
		HudPanel.Reset();
	}

private:
	TUniquePtr<FIoStoreOnDemandHudPanel> HudPanel;
#if UE_IAX_DEBUG_EVENTS_ENABLED
	TUniquePtr<FIoStoreOnDemandStreamingVisualizer> StreamingVisualizer;
#endif
};

} // namespace UE::IoStore

IMPLEMENT_MODULE(UE::IoStore::FIoStoreOnDemandDebugModule, IoStoreOnDemandDebug)
