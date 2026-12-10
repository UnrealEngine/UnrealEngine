// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "IImageWrapperModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "ShaderPlatformCachedIniValue.h"
#include "Stylization/StylizationPipeline.h"
#include "TextureSynthesisShaderUtils.h"

namespace UE::TextureSynthesis
{
namespace ShadersModulePrivate
{
// Read-only: the set of global shaders must not change while a shader map is in use.
TAutoConsoleVariable<bool> CVarCookShaders(
	TEXT("r.TextureSynthesis.CookShaders"),
	false,
	TEXT("Whether cooked global shader maps hold the texture synthesis shaders (read-only; set it in [SystemSettings] of the project's DefaultEngine.ini ")
	TEXT("and recook after a change). A cooked game must run with the value it was cooked with. Editor shader maps always hold them."),
	ECVF_ReadOnly);
}

bool ShouldCookTextureSynthesisShaders(EShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<bool> CookShaders(ShadersModulePrivate::CVarCookShaders.AsVariable());
	return CookShaders.Get(Platform);
}
}

/**
 * GPU stages of the texture synthesis: the Baking part (mesh map bakes, lighting cache, layer stack) and the Stylization
 * part (base stylization, lip color, FNv1 reprojection, texture request). The module loads at PostConfigInit, so that
 * the shader directory mapping exists before the global shaders load.
 */
class FTextureSynthesisShadersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TextureSynthesis"));
		checkf(Plugin.IsValid(), TEXT("TextureSynthesisShaders is a module of the plugin TextureSynthesis, which the plugin manager does not know."));
		const FString ShaderDirectory = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/TextureSynthesis"), ShaderDirectory);

		// The PNG readers of the lip mask and the preset masks may run on any thread, where a module cannot be loaded;
		// they find ImageWrapper loaded here (GetModuleChecked).
		FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	}

	virtual void ShutdownModule() override
	{
		// The default lip coverage load and FNv1 sampling map build run this module's code on tasks.
		UE::TextureSynthesis::Stylization::WaitForDefaultBuilds();
	}
};

IMPLEMENT_MODULE(FTextureSynthesisShadersModule, TextureSynthesisShaders)
