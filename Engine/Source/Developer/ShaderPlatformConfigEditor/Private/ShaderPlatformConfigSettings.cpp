// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderPlatformConfigSettings.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "ShaderPlatformConfig.h"

inline ERHIBindlessConfiguration RHIBindlessConfigurationFromSetting(EBindlessConfigurationSetting InSetting)
{
	switch (InSetting)
	{
	default:
	case EBindlessConfigurationSetting::Disabled:   return ERHIBindlessConfiguration::Disabled;
	case EBindlessConfigurationSetting::RayTracing: return ERHIBindlessConfiguration::RayTracing;
	case EBindlessConfigurationSetting::Minimal:    return ERHIBindlessConfiguration::Minimal;
	case EBindlessConfigurationSetting::All:        return ERHIBindlessConfiguration::All;
	}
}

UShaderPlatformConfigSettings::UShaderPlatformConfigSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const TCHAR* UShaderPlatformConfigSettings::GetConfigOverridePlatform() const
{
	return *ConfigPlatform;
}

void UShaderPlatformConfigSettings::OverridePerObjectConfigSection(FString& InOutSectionName)
{
	if (!ConfigSection.IsEmpty())
	{
		InOutSectionName = ConfigSection;
	}
}

bool UShaderPlatformConfigSettings::CanEditBindlessConfiguration() const
{
	return FDataDrivenShaderPlatformInfo::GetSupportsBindless(ShaderPlatform);
}

bool UShaderPlatformConfigSettings::IsBindlessEnabledForGraphics() const
{
	return IsBindlessEnabledForAnyGraphics(RHIBindlessConfigurationFromSetting(BindlessConfiguration));
}

void UShaderPlatformConfigSettings::SetConfiguration(EShaderPlatform InShaderPlatform, const TCHAR* InConfigSection)
{
	ShaderPlatform = InShaderPlatform;
	ConfigPlatform = ShaderPlatformToPlatformName(InShaderPlatform).ToString();
	ConfigSection = InConfigSection;

	LoadConfig();
}
