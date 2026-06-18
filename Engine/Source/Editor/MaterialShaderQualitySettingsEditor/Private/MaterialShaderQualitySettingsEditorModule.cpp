// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "MaterialShaderQualitySettings.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"

class FMaterialShaderQualitySettingsEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UMaterialShaderQualitySettings::OnResolveConfigPlatformName.BindStatic(&FMaterialShaderQualitySettingsEditorModule::ResolveConfigPlatformName);
	}

	virtual void ShutdownModule() override
	{
		UMaterialShaderQualitySettings::OnResolveConfigPlatformName.Unbind();
	}

private:
	static FString ResolveConfigPlatformName(FName ShaderPlatformName)
	{
		if (ITargetPlatformManagerModule* TargetPlatformManager = GetTargetPlatformManager())
		{
			if (const ITargetPlatform* TargetPlatform = TargetPlatformManager->FindTargetPlatformWithSupport(TEXT("ShaderFormat"), ShaderPlatformName))
			{
				return TargetPlatform->IniPlatformName();
			}
		}
		return FString();
	}
};

IMPLEMENT_MODULE(FMaterialShaderQualitySettingsEditorModule, MaterialShaderQualitySettingsEditor);
