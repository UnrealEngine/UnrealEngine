// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ManagedStorageHudPanel.h"

#include "HAL/IPlatformFileManagedStorageWrapper.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

namespace UE::ManagedStorage
{

class FManagedStorageDebugModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE_LOGF(LogPlatformFileManagedStorage, Log, "Initializing 'ManagedStorageDebug'");
		HudPanel = MakeUnique<FManagedStorageHudPanel>();
	}

	virtual void ShutdownModule() override
	{
		HudPanel.Reset();
	}

private:
	TUniquePtr<FManagedStorageHudPanel> HudPanel;
};

} // namespace UE::ManagedStorage

IMPLEMENT_MODULE(UE::ManagedStorage::FManagedStorageDebugModule, ManagedStorageDebug)
