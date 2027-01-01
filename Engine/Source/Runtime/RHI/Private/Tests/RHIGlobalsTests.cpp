// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicRHI.h"
#include "HardwareInfo.h"
#include "Misc/AutomationTest.h"
#include "UObject/NameTypes.h"

namespace UE::RHI::Tests
{
	static int32 NumGPUCrashNotifications = 0;

	static void CountGPUCrashNotification()
	{
		++NumGPUCrashNotifications;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIGPUCrashNotificationTest,
	"System.RHI.Globals.GPUCrashNotification",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIGPUCrashNotificationTest::RunTest(const FString& Parameters)
{
	using namespace UE::RHI::Tests;

	NumGPUCrashNotifications = 0;
	FRHIGlobals Globals;

	Globals.NotifyGPUCrash();
	TestEqual(TEXT("Notifications without a handler"), NumGPUCrashNotifications, 0);

	Globals.OnGPUCrash = &CountGPUCrashNotification;
	Globals.NotifyGPUCrash();
	TestEqual(TEXT("Notifications after one crash"), NumGPUCrashNotifications, 1);

	Globals.OnGPUCrash = nullptr;
	Globals.NotifyGPUCrash();
	TestEqual(TEXT("Notifications after the handler is removed"), NumGPUCrashNotifications, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIHardwareInfoTest,
	"System.RHI.Globals.HardwareInfo",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIHardwareInfoTest::RunTest(const FString& Parameters)
{
	// Screenshot folders are named after these keys and values.
	TestEqual(TEXT("RHI key"), NAME_RHI.ToString(), FString(TEXT("RHI")));
	TestEqual(TEXT("Texture format key"), NAME_TextureFormat.ToString(), FString(TEXT("TextureFormat")));
	TestEqual(TEXT("Device type key"), NAME_DeviceType.ToString(), FString(TEXT("DeviceType")));

	// Only these RHIs register their name. Any other one that starts to would move its screenshots to another folder.
	FString ExpectedName;
	switch (RHIGetInterfaceType())
	{
	case ERHIInterfaceType::D3D11:
	case ERHIInterfaceType::D3D12:
	case ERHIInterfaceType::Vulkan:
	case ERHIInterfaceType::OpenGL:
		ExpectedName = GDynamicRHI->GetNonValidationRHI()->GetName();
		break;
	default:
		break;
	}
	TestEqualSensitive(TEXT("Name of the running RHI"), FHardwareInfo::GetHardwareInfo(NAME_RHI), ExpectedName);

	TGuardValue<TMap<FName, FString>> RestoreHardwareInfo(GRHIGlobals.HardwareInfo, TMap<FName, FString>());

	TestEqual(TEXT("Value that is not registered"), FHardwareInfo::GetHardwareInfo(NAME_RHI), FString());
	TestEqual(TEXT("Details when nothing is registered"), FHardwareInfo::GetHardwareDetailsString(), FString());

	FHardwareInfo::RegisterHardwareInfo(NAME_RHI, TEXT("First"));
	FHardwareInfo::RegisterHardwareInfo(NAME_DeviceType, TEXT("Device"));
	FHardwareInfo::RegisterHardwareInfo(NAME_RHI, TEXT("Second"));

	TestEqual(TEXT("Value that is registered twice"), FHardwareInfo::GetHardwareInfo(NAME_RHI), FString(TEXT("Second")));
	TestEqual(TEXT("Details in registration order"), FHardwareInfo::GetHardwareDetailsString(), FString(TEXT("RHI=Second, DeviceType=Device")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
