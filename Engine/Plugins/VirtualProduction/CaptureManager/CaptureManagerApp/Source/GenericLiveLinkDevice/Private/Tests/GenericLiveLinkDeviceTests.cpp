// Copyright Epic Games, Inc. All Rights Reserved.

#include "Archive/GenericLiveLinkArchiveDevice.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenericLiveLinkArchiveDeviceCreationTest, "CaptureManager.GenericLiveLinkArchiveDevice.Creation",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FGenericLiveLinkArchiveDeviceCreationTest::RunTest(const FString& Parameters)
{
	UGenericLiveLinkArchiveDevice* Device = NewObject<UGenericLiveLinkArchiveDevice>();

	TestNotNull(TEXT("Device Not Null"), Device);
	TestTrue(TEXT("Device Implements Ingest Capability"), Device->Implements<ULiveLinkDeviceCapability_Ingest>());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenericLiveLinkArchiveDeviceIngestTakeAsyncTest, "CaptureManager.GenericLiveLinkArchiveDevice.IngestTakeAsync",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FGenericLiveLinkArchiveDeviceIngestTakeAsyncTest::RunTest(const FString& Parameters)
{
	UGenericLiveLinkArchiveDevice* Device = NewObject<UGenericLiveLinkArchiveDevice>();

	TestNotNull(TEXT("Device Not Null"), Device);
	TestTrue(TEXT("Device Implements Ingest Capability"), Device->Implements<ULiveLinkDeviceCapability_Ingest>());

	UIngestCapability_ProcessHandle* IngestProcessHandle =
		ILiveLinkDeviceCapability_Ingest::Execute_PrepareIngestProcess(Device, 0);
	TestNotNull(TEXT("Ingest Process Handle Not Null"), IngestProcessHandle);

	static constexpr UIngestCapability_Options* Options = nullptr;
	IngestProcessHandle->Run(Options);

	return true;
}