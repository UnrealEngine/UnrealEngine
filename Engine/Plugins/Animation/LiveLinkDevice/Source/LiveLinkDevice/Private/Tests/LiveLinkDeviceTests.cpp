// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkDeviceTests.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "UObject/ScriptInterface.h"

#include "LiveLinkDeviceSubsystem.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceBaseTest, "LiveLinkHub.Devices.Base",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceBaseTest::RunTest(const FString& Parameters)
{
	// Device is actually ULiveLinkDevice_BaseTest, but we only have a base class pointer
	ULiveLinkDevice* UnknownDevice = NewObject<ULiveLinkDevice_BaseTest>();

	// Can still query and retrieve the implemented capabilities.
	TestTrueExpr(UnknownDevice->Implements<ULiveLinkDeviceCapability_BaseTest>());

	TScriptInterface<ILiveLinkDeviceCapability_BaseTest> TestCapability =
		TScriptInterface<ILiveLinkDeviceCapability_BaseTest>(UnknownDevice);

	TestNotNull(
		TEXT("TScriptInterface<ILiveLinkDeviceCapability_BaseTest> GetInterface()"),
		TestCapability.GetInterface()
	);

	const int32 RandomValue = FMath::Rand32();
	ILiveLinkDeviceCapability_BaseTest::Execute_SetValue(UnknownDevice, RandomValue);
	TestEqual(
		TEXT("Randomly generated value set through interface"),
		RandomValue,
		ILiveLinkDeviceCapability_BaseTest::Execute_GetValue(UnknownDevice)
	);

	ULiveLinkDeviceSubsystem* Subsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();
	Subsystem->AddDevice(UnknownDevice);
	Subsystem->RemoveDevice(UnknownDevice);

	return true;
}
