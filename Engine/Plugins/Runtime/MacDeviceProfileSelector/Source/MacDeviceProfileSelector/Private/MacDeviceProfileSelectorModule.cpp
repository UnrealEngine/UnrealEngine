// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MacDeviceProfileSelectorModule.h"
#include "Modules/ModuleManager.h"
#include "DynamicRHI.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Internationalization/Regex.h"

IMPLEMENT_MODULE(FMacDeviceProfileSelectorModule, MacDeviceProfileSelector);


static TSet<FString> GetRHIDeviceProfileNames(const FString& BaseProfileName)
{
	// The platform name is inserted into the regex without escaping.
	for (TCHAR C : BaseProfileName)
	{
		checkf(FChar::IsAlnum(C) || C == TCHAR('_'),
			TEXT("BaseProfileName '%s' contains unexpected character '%c'"), *BaseProfileName, C);
	}

	TSet<FString> RHIProfileNames;
	const FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
	if (DeviceProfilesConfig == nullptr)
	{
		return RHIProfileNames;
	}

	const FRegexPattern RHIProfilePattern(
		FString::Printf(TEXT("^%s_(\\w+) DeviceProfile$"), *BaseProfileName));
	const int32 DeviceProfileSuffixLen = FString(TEXT(" DeviceProfile")).Len();
	for (const auto& [SectionName, Section] : *DeviceProfilesConfig)
	{
		FRegexMatcher Matcher(RHIProfilePattern, SectionName);
		if (Matcher.FindNext())
		{
			RHIProfileNames.Add(SectionName.Left(SectionName.Len() - DeviceProfileSuffixLen));
		}
	}
	return RHIProfileNames;
}


const FString FMacDeviceProfileSelectorModule::GetRuntimeDeviceProfileName()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMacDeviceProfileSelectorModule::GetRuntimeDeviceProfileName);

	static FString ProfileName;

	if (ProfileName.IsEmpty())
	{
		// Mac, MacEditor, MacClient, or MacServer
		ProfileName = FPlatformProperties::PlatformName();

		if (FApp::CanEverRender())
		{
			// Avoid loading MetalRHI when no RHI-specific profiles exist.
			TSet<FString> ConfigRHIProfileNames = GetRHIDeviceProfileNames(ProfileName);

			if (ConfigRHIProfileNames.Num() > 0)
			{
				FString TmpProfileName = ProfileName + TCHAR('_') + GetSelectedDynamicRHIModuleName(false);
				if (ConfigRHIProfileNames.Contains(TmpProfileName))
				{
					ProfileName = MoveTemp(TmpProfileName);
				}
				else if (TmpProfileName.Contains(TEXT("_ES31")))
				{
					TmpProfileName = ProfileName + TEXT("_ES31");
					if (ConfigRHIProfileNames.Contains(TmpProfileName))
					{
						ProfileName = MoveTemp(TmpProfileName);
					}
				}
			}
		}
	}

	const FString* ConfigProfile = FPlatformMisc::GetConfigRulesVariable(TEXT("Profile"));
	if (ConfigProfile != nullptr)
	{
		ProfileName = *ConfigProfile;
		UE_LOGF(LogInit, Log, "Using ConfigRules Profile: [%ls]", *ProfileName);
	}

	UE_LOGF(LogInit, Log, "Selected Device Profile: [%ls]", *ProfileName);
	return ProfileName;
}
