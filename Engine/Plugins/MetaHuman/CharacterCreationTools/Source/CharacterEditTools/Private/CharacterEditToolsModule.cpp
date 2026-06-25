// Copyright Epic Games, Inc. All Rights Reserved.

// Modules
#include "Modules/ModuleManager.h"

// CharacterEditTools
#include "CharacterEditToolsLog.h"
#include "Style/CharacterEditToolsStyle.h"

DEFINE_LOG_CATEGORY(LogCharacterEditTools);

/** Hosts the shared tooling models/configs/commands and registers the shared command-icon style set. */
class FCharacterEditToolsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FCharacterEditToolsStyle::Register();
	}

	virtual void ShutdownModule() override
	{
		FCharacterEditToolsStyle::Unregister();
	}
};

IMPLEMENT_MODULE(FCharacterEditToolsModule, CharacterEditTools);
