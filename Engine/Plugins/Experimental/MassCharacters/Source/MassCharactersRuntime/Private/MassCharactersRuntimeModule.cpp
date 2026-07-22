// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterClientConfig.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterPawnConfigRegistry.h"
#include "MassCharacterTransformNetSerializer.h"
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
	}

	virtual void ShutdownModule() override
	{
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

		FMassCharacterTransformNetSerializer::UnregisterIfActive();
	}

private:
	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FMassCharactersRuntimeModule, MassCharactersRuntime)
