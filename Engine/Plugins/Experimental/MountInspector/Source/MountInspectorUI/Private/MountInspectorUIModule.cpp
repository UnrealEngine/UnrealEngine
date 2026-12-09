// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "HAL/IConsoleManager.h"
#include "Host/MountInspectorHost.h"
#include "Templates/UniquePtr.h"

class FMountInspectorUIModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FModuleManager::LoadModuleChecked<IModuleInterface>("MountInspector");

		Host = MakeUnique<FMountInspectorHost>();
		ToggleCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("MountInspector.Toggle"),
			TEXT("Opens or closes the mount inspector panel."),
			FConsoleCommandDelegate::CreateRaw(Host.Get(), &FMountInspectorHost::Toggle));
	}

	virtual void ShutdownModule() override
	{
		ToggleCommand.Reset();
		Host.Reset();
	}

private:
	TUniquePtr<FMountInspectorHost> Host;
	TUniquePtr<FAutoConsoleCommand> ToggleCommand;
};

#else

/** The debug info is compiled out, so there is nothing to show. */
class FMountInspectorUIModule final : public IModuleInterface
{
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

IMPLEMENT_MODULE(FMountInspectorUIModule, MountInspectorUI)
