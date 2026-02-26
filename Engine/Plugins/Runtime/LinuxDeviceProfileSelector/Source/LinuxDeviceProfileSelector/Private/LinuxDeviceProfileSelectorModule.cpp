// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinuxDeviceProfileSelectorModule.h"
#include "Modules/ModuleManager.h"
#include "IHeadMountedDisplayModule.h"
#include "StereoRendering.h"

IMPLEMENT_MODULE(FLinuxDeviceProfileSelectorModule, LinuxDeviceProfileSelector);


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

		if (!IsRunningDedicatedServer() && IStereoRendering::IsStartInVR() && IHeadMountedDisplayModule::IsAvailable())
		{
				if (!GIsEditor || IHeadMountedDisplayModule::Get().IsStandaloneStereoOnlyDevice())
				{
					// Add support for proper profile identification on Linux platforms that support XR
					FString HMDRequestedProfileName = IHeadMountedDisplayModule::Get().GetDeviceSystemName();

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
#endif
	}

	UE_LOG(LogLinux, Log, TEXT("Selected Device Profile: [%s]"), *ProfileName);
	return ProfileName;
}

