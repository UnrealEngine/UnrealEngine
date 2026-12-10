// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CharacterEditToolsShaderPaths.h"

// Core
#include "Misc/Paths.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

// Projects
#include "Interfaces/IPluginManager.h"

// RenderCore
#include "ShaderCore.h"

/**
 * Global shaders of the Character Creation Tools.
 * Loads at PostConfigInit and maps the plugin Shaders/ directory to /Plugin/CharacterCreationTools,
 * so global shaders in this module are known before the global shader map is compiled.
 */
class FCharacterEditToolsShadersModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	//~ End IModuleInterface
};

void FCharacterEditToolsShadersModule::StartupModule()
{
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT(CHARACTER_EDIT_TOOLS_PLUGIN_NAME)))
	{
		// The mapping cannot be removed and outlives a module reload; adding it again asserts.
		if (!AllShaderSourceDirectoryMappings().Contains(TEXT(CHARACTER_EDIT_TOOLS_SHADER_ROOT)))
		{
			const FString PluginShaderDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
			AddShaderSourceDirectoryMapping(TEXT(CHARACTER_EDIT_TOOLS_SHADER_ROOT), PluginShaderDir);
		}
	}
}

IMPLEMENT_MODULE(FCharacterEditToolsShadersModule, CharacterEditToolsShaders);
