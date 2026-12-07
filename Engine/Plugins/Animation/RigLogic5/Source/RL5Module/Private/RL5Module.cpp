// Copyright Epic Games, Inc. All Rights Reserved.

#include "RL5Module.h"

#include "DNA3Module.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Modules/ModuleManager.h"
#include "RL5ImageExtension.h"
#include "RL5Residency.h"
#include "RL5Settings.h"
#include "RL5SharedRig.h"

DEFINE_LOG_CATEGORY(LogRL5);

FRL5Module::FRL5Module() = default;

FRL5Module::~FRL5Module() = default;

void FRL5Module::StartupModule()
{
	ImageExtension = MakeUnique<FRL5ImageExtension>();
	FDNA3Module::Get().RegisterImageExtension(ImageExtension.Get());
	GetDefault<URL5Settings>()->SetConsoleVariableDefaults();
	ListResidenciesCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("a.RigLogic5.ListResidencies"),
		TEXT("Prints one line a DNA3 asset's residency: its asset, policies, representation, the finest LOD in use and the finest LOD resident."),
		FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Output)
		{
			if (URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr)
			{
				Rigs->ListResidencies(Output);
			}
		}),
		ECVF_Default);
}

// Past the subsystem's Deinitialize no world ticks and the plugin holds no residency - a node's Bind holds one for its
// call alone - so the release left is a node's Bind between that wait and this one, which this one ends ahead of the
// pipe's own end with this object.
void FRL5Module::ShutdownModule()
{
	if (ListResidenciesCommand != nullptr)
	{
		IConsoleManager::Get().UnregisterConsoleObject(ListResidenciesCommand);
		ListResidenciesCommand = nullptr;
	}
	FRL5Residency::WaitForReleases();
	if (FDNA3Module* DNA3Module = FDNA3Module::GetIfLoaded())
	{
		DNA3Module->UnregisterImageExtension(ImageExtension.Get());
	}
	ImageExtension.Reset();
}

bool FRL5Module::SupportsDynamicReloading()
{
	return false;
}

// UE_MODULE_NAME is this module's own name, given by the build.
UE::Tasks::FPipe& FRL5Module::GetReleasePipe()
{
	return FModuleManager::GetModuleChecked<FRL5Module>(UE_MODULE_NAME).ReleasePipe;
}

IMPLEMENT_MODULE(FRL5Module, RL5Module)
