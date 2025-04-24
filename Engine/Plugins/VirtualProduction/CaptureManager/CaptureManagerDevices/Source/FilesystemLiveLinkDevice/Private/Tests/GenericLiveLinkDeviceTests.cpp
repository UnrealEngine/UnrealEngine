// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilesystemLiveLinkDevice.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenericLiveLinkArchiveDeviceCreationTest, "CaptureManager.FilesystemLiveLinkDevice.Creation",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FGenericLiveLinkArchiveDeviceCreationTest::RunTest(const FString& Parameters)
{
	UFilesystemLiveLinkDevice* Device = NewObject<UFilesystemLiveLinkDevice>();

	TestNotNull(TEXT("Device Not Null"), Device);
	TestTrue(TEXT("Device Implements Ingest Capability"), Device->Implements<ULiveLinkDeviceCapability_Ingest>());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenericLiveLinkArchiveDeviceIngestTakeAsyncTest, "CaptureManager.FilesystemLiveLinkDevice.IngestTakeAsync",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FGenericLiveLinkArchiveDeviceIngestTakeAsyncTest::RunTest(const FString& Parameters)
{
	UFilesystemLiveLinkDevice* Device = NewObject<UFilesystemLiveLinkDevice>();

	TestNotNull(TEXT("Device Not Null"), Device);
	TestTrue(TEXT("Device Implements Ingest Capability"), Device->Implements<ULiveLinkDeviceCapability_Ingest>());

	UIngestCapability_ProcessHandle* IngestProcessHandle =
		ILiveLinkDeviceCapability_Ingest::Execute_CreateIngestProcess(Device, 0, EIngestCapability_ProcessConfig::Ingest);
	TestNotNull(TEXT("Ingest Process Handle Not Null"), IngestProcessHandle);

	static constexpr UIngestCapability_Options* Options = nullptr;
	ILiveLinkDeviceCapability_Ingest::Execute_RunIngestProcess(Device, IngestProcessHandle, Options);

	return true;
}