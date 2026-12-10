// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIShaderPlatformConfig.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "DataDrivenShaderPlatformInfo.h"

#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#endif

FConfigCacheIni* UE::RHIShaderPlatformConfig::GetShaderFormatConfigCacheIni(FName ShaderFormat)
{
#if WITH_EDITOR
	if (ITargetPlatform* TargetPlatform = GetTargetPlatformManager()->FindTargetPlatformWithSupport(TEXT("ShaderFormat"), ShaderFormat))
	{
		return TargetPlatform->GetConfigSystem();
	}
#endif

	return GConfig;
}

void UE::RHIShaderPlatformConfig::GetConfigSectionNameForShaderPlatform(FStringBuilderBase& OutSectionName, EShaderPlatform ShaderPlatform)
{
	FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform).ToString(OutSectionName);
	OutSectionName.InsertAt(0, TEXT("ShaderPlatformConfig "));
}

bool UE::RHIShaderPlatformConfig::ForEachValueInSectionForShaderPlatform(
	FConfigCacheIni* Config,
	EShaderPlatform ShaderPlatform,
	FStringBuilderBase& OutSectionName,
	TFunctionRef<void (FName Key, const FString& Value)> Visitor)
{
	GetConfigSectionNameForShaderPlatform(OutSectionName, ShaderPlatform);

	return Config->ForEachValueInSection(*OutSectionName, GEngineIni, Visitor);
}

bool UE::RHIShaderPlatformConfig::ForEachValueInSectionForShaderPlatform(
	EShaderPlatform ShaderPlatform,
	FStringBuilderBase& OutSectionName,
	TFunctionRef<void (FName Key, const FString& Value)> Visitor)
{
	const FName ShaderFormat = FDataDrivenShaderPlatformInfo::GetShaderFormat(ShaderPlatform);
	if (FConfigCacheIni* Config = UE::RHIShaderPlatformConfig::GetShaderFormatConfigCacheIni(ShaderFormat))
	{
		return ForEachValueInSectionForShaderPlatform(Config, ShaderPlatform, OutSectionName, Visitor);
	}

	return false;
}

bool UE::RHIShaderPlatformConfig::GetConfigValueForShaderPlatform(FConfigCacheIni* Config, EShaderPlatform ShaderPlatform, FStringView SettingName, FString& OutValue)
{
	TStringBuilder<64> SectionName;
	GetConfigSectionNameForShaderPlatform(SectionName, ShaderPlatform);
	return Config->GetString(*SectionName, *FString(SettingName), OutValue, GEngineIni);
}

bool UE::RHIShaderPlatformConfig::GetConfigValueForShaderPlatform(EShaderPlatform ShaderPlatform, FStringView SettingName, FString& OutValue)
{
	const FName ShaderFormat = FDataDrivenShaderPlatformInfo::GetShaderFormat(ShaderPlatform);
	if (FConfigCacheIni* Config = UE::RHIShaderPlatformConfig::GetShaderFormatConfigCacheIni(ShaderFormat))
	{
		return GetConfigValueForShaderPlatform(Config, ShaderPlatform, SettingName, OutValue);
	}

	return false;
}
