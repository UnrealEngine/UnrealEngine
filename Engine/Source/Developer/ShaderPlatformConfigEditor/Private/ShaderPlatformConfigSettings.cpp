// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderPlatformConfigSettings.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "RHIStrings.h"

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

TArray<FString> UShaderPlatformConfigSettings::GetBindlessConfigurationOptions() const
{
	TArray<FString> Result;
	Result.Emplace(GetBindlessConfigurationString(ERHIBindlessConfiguration::Disabled));
	Result.Emplace(GetBindlessConfigurationString(ERHIBindlessConfiguration::RayTracing));
	Result.Emplace(GetBindlessConfigurationString(ERHIBindlessConfiguration::Minimal));
	Result.Emplace(GetBindlessConfigurationString(ERHIBindlessConfiguration::All));
	return Result;
}

void UShaderPlatformConfigSettings::SetConfiguration(EShaderPlatform InShaderPlatform, const TCHAR* InConfigSection)
{
	ShaderPlatform = InShaderPlatform;
	ConfigPlatform = ShaderPlatformToPlatformName(InShaderPlatform).ToString();
	ConfigSection = InConfigSection;

	LoadConfig();
}
