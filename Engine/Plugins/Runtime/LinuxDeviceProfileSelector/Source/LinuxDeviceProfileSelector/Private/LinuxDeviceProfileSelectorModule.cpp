// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinuxDeviceProfileSelectorModule.h"
#include "Modules/ModuleManager.h"
#include "IHeadMountedDisplayModule.h"
#include "StereoRendering.h"
#if !UE_SERVER
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#endif

IMPLEMENT_MODULE(FLinuxDeviceProfileSelectorModule, LinuxDeviceProfileSelector);

#if !UE_SERVER
namespace UE::LinuxDeviceProfileSelector::Private
{
	// Mirrors how LinuxDynamicRHI.cpp picks ES3.1 (keep in sync). Runs before the RHI exists, so it can't check device support.
	static bool IsFeatureLevelES31Requested()
	{
		const TCHAR* CommandLine = FCommandLine::Get();
		if (FParse::Param(CommandLine, TEXT("sm5")) || FParse::Param(CommandLine, TEXT("sm6")))
		{
			return false;
		}

		if (FParse::Param(CommandLine, TEXT("es31")) || FParse::Param(CommandLine, TEXT("FeatureLevelES31")) || FParse::Param(CommandLine, TEXT("FeatureLevelES3_1")))
		{
			return true;
		}

		FString PreferredFeatureLevelName;
		if (!GConfig->GetString(TEXT("D3DRHIPreference"), TEXT("PreferredFeatureLevel"), PreferredFeatureLevelName, GGameUserSettingsIni)
			|| PreferredFeatureLevelName != TEXT("es31"))
		{
			return false;
		}

		TArray<FString> TargetedShaderFormats;
		GConfig->GetArray(TEXT("/Script/LinuxTargetPlatform.LinuxTargetSettings"), TEXT("TargetedRHIs"), TargetedShaderFormats, GEngineIni);
		return TargetedShaderFormats.ContainsByPredicate([](const FString& ShaderFormatName)
		{
			return ShaderFormatName.StartsWith(TEXT("SF_VULKAN_ES31"));
		});
	}
}
#endif // !UE_SERVER


void FLinuxDeviceProfileSelectorModule::StartupModule()
{
}


void FLinuxDeviceProfileSelectorModule::ShutdownModule()
{
}


FString const FLinuxDeviceProfileSelectorModule::GetRuntimeDeviceProfileName()
{
	static FString ProfileName;

	if (ProfileName.IsEmpty())
	{
#if UE_IS_COOKED_EDITOR
		// some heuristics to determine a cooked editor
		ProfileName = TEXT("LinuxCookedEditor");
#else
		// [RCL] 2015-09-22 FIXME: support different environments
		ProfileName = FPlatformProperties::PlatformName();

		if (!IsRunningDedicatedServer() && !GIsEditor && IHeadMountedDisplayModule::IsAvailable())
		{
			IHeadMountedDisplayModule& HMDModule = IHeadMountedDisplayModule::Get();
			if (HMDModule.IsStandaloneStereoOnlyDevice())
			{
				// Add support for proper profile identification on Linux platforms that support XR
				FString HMDRequestedProfileName = HMDModule.GetDeviceSystemName();

				if (!HMDRequestedProfileName.IsEmpty())
				{
					FString RuntimeName, DeviceDriverName;

					// if DeviceSystemName includes a "Runtime:Device" use the Device part.  Otherwise just use the whole string
					if (HMDRequestedProfileName.Split(TEXT(":"), &RuntimeName, &DeviceDriverName))
					{
						DeviceDriverName.TrimStartAndEndInline();

						if (!DeviceDriverName.IsEmpty())
						{
							ProfileName = DeviceDriverName;
						}
					}
					else
					{
						ProfileName = HMDRequestedProfileName;
					}
				}
			}
		}

#if !UE_SERVER
		// Like the Windows selector, use the general ES3.1 device profile when ES3.1 is requested. If the RHI later finds no ES3.1
		// support it boots SM5/SM6 with this profile still applied; any Vulkan device that runs SM5/SM6 should support ES3.1.
		if (!IsRunningDedicatedServer() && !GIsEditor && FApp::CanEverRender() && UE::LinuxDeviceProfileSelector::Private::IsFeatureLevelES31Requested())
		{
			const FString ES31ProfileName = ProfileName + TEXT("_ES31");
			if (GConfig->DoesSectionExist(*FString::Printf(TEXT("%s DeviceProfile"), *ES31ProfileName), GDeviceProfilesIni))
			{
				ProfileName = ES31ProfileName;
			}
		}
#endif // !UE_SERVER
#endif
	}

	UE_LOGF(LogLinux, Log, "Selected Device Profile: [%ls]", *ProfileName);
	return ProfileName;
}

