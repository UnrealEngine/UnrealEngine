// Copyright Epic Games, Inc. All Rights Reserved.

#include "Interfaces/IPluginManager.h"
#include "MassCharacterClientConfig.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterPawnConfigRegistry.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

class FMassCharactersRuntimeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Eagerly register the global (empty-prefix) cvar set so "mass.characters.*" exist at boot.
		FMassCharacterClientConfigBindings GlobalBindings;
		GlobalBindings.CVarPrefix = NAME_None;
		FMassCharacterCVarRegistry::RegisterPrefix(GlobalBindings);

		// Settings-driven entry point for projects that don't use a Game Feature plugin.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(
			&FMassCharacterCVarRegistry::ScanAndRegisterFromSettings);

		// Non-GF plugins can ship cvar values via [ConsoleVariables] but the engine doesn't auto-Set
		// those on mount; reapply merged inis on each new plugin to pick them up.
		PluginMountedHandle = IPluginManager::Get().OnNewPluginMounted().AddLambda(
			[](IPlugin&)
			{
				FMassCharacterCVarRegistry::ApplyINIOverridesFromMergedConfigs();
			});
	}

	virtual void ShutdownModule() override
	{
		if (PluginMountedHandle.IsValid())
		{
			IPluginManager::Get().OnNewPluginMounted().Remove(PluginMountedHandle);
			PluginMountedHandle.Reset();
		}
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}

		// Sweeps any registry entries whose owning GFA didn't deactivate cleanly (editor restart,
		// abnormal teardown) so the strong refs to pawn-config assets don't outlive the module.
		FMassCharacterPawnConfigRegistry::Clear();

		// Drop cvars before the module image (owner of FieldName/HelpText literals) unloads.
		FMassCharacterCVarRegistry::UnregisterAll();
	}

private:
	FDelegateHandle PluginMountedHandle;
	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FMassCharactersRuntimeModule, MassCharactersRuntime)
