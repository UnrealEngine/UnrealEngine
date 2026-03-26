// Copyright Epic Games, Inc. All Rights Reserved.

#include "WindowsDeviceProfileSelectorModule.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "DynamicRHI.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"

IMPLEMENT_MODULE(FWindowsDeviceProfileSelectorModule, WindowsDeviceProfileSelector);


void FWindowsDeviceProfileSelectorModule::StartupModule()
{
}


void FWindowsDeviceProfileSelectorModule::ShutdownModule()
{
}

const FString FWindowsDeviceProfileSelectorModule::GetRuntimeDeviceProfileName()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FWindowsDeviceProfileSelectorModule::GetRuntimeDeviceProfileName);

	static FString ProfileName;

	if (ProfileName.IsEmpty())
	{
#if defined(WINDOWS_OVERRIDE_DEVICEPROFILE_NAME)
		// overridden device profile name, typically for Windows-based platform extensions
		ProfileName = WINDOWS_OVERRIDE_DEVICEPROFILE_NAME;
#elif UE_IS_COOKED_EDITOR
		// some heuristics to determine a cooked editor
		ProfileName = TEXT("WindowsCookedEditor");
#else
		// Windows, WindowsEditor, WindowsClient, or WindowsServer
		ProfileName = FPlatformProperties::PlatformName();
#endif

		if (FApp::CanEverRender())
		{
			FString TmpProfileName = ProfileName + TCHAR('_') + GetSelectedDynamicRHIModuleName(false);
			if (GConfig->DoesSectionExist(*FString::Printf(TEXT("%s DeviceProfile"), *TmpProfileName), GDeviceProfilesIni))
			{
				// Use RHI specific device profile if exist
				ProfileName = MoveTemp(TmpProfileName);
			}
			else if (TmpProfileName.Contains(TEXT("_ES31")))
			{
				TmpProfileName = ProfileName + TEXT("_ES31");
				if (GConfig->DoesSectionExist(*FString::Printf(TEXT("%s DeviceProfile"), *TmpProfileName), GDeviceProfilesIni))
				{
					// General ES31 device profile
					ProfileName = MoveTemp(TmpProfileName);
				}
			}
		}
	}
	
	// Use override from ConfigRules if set
	const FString* ConfigProfile = FPlatformMisc::GetConfigRulesVariable(TEXT("Profile"));
	if (ConfigProfile != nullptr)
	{
		ProfileName = *ConfigProfile;
		UE_LOG(LogWindows, Log, TEXT("Using ConfigRules Profile: [%s]"), *ProfileName);
	}

	return ProfileName;
}
