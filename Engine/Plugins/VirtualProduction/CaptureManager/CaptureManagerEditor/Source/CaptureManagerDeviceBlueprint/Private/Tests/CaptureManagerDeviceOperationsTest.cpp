// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerDeviceBlueprintLibrary.h"

#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::CaptureManager::DeviceOperationsTest
{

static FCaptureManagerBatchDownloadRequest MakeValidRequest()
{
	FCaptureManagerBatchDownloadRequest Request;
	Request.Endpoint.IpAddress = TEXT("192.168.1.40");
	Request.TakeNames = { TEXT("Take_001") };
	Request.DownloadRootDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CaptureManagerDeviceOperationsTest"));
	return Request;
}

/** A request rejected before any work settles before the call returns, as an Error with the InvalidArgument label. */
static bool TestRejected(FAutomationTestBase& InTest, const TCHAR* InWhat, UAsyncFunctionResult* InResult)
{
	const bool bComplete = InTest.TestTrue(FString::Printf(TEXT("%s: settled before returning"), InWhat), InResult->bIsComplete);
	const bool bLabeled = InTest.TestTrue(FString::Printf(TEXT("%s: [InvalidArgument] error, got '%s'"), InWhat, *InResult->Error),
		InResult->Error.StartsWith(TEXT("[InvalidArgument] ")));
	InTest.TestFalse(FString::Printf(TEXT("%s: not rooted"), InWhat), InResult->IsRooted());
	return bComplete && bLabeled;
}

}

using namespace UE::CaptureManager::DeviceOperationsTest;

static constexpr EAutomationTestFlags DeviceOperationsTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureManagerDeviceListTakesRejectsInvalidEndpointTest,
	"CaptureManager.Scripting.Device.Operations.ListDeviceTakesRejectsInvalidEndpoint", DeviceOperationsTestFlags)
bool FCaptureManagerDeviceListTakesRejectsInvalidEndpointTest::RunTest(const FString& Parameters)
{
	FCaptureManagerDeviceEndpoint Empty;
	Empty.IpAddress.Reset();
	TestRejected(*this, TEXT("Empty address"), UCaptureManagerDeviceBlueprintLibrary::ListDeviceTakes(Empty));

	FCaptureManagerDeviceEndpoint NotIpv4;
	NotIpv4.IpAddress = TEXT("my-phone.local");
	TestRejected(*this, TEXT("Host name"), UCaptureManagerDeviceBlueprintLibrary::ListDeviceTakes(NotIpv4));

	FCaptureManagerDeviceEndpoint BadPort;
	BadPort.IpAddress = TEXT("192.168.1.40");
	BadPort.Port = 0;
	TestRejected(*this, TEXT("Port 0"), UCaptureManagerDeviceBlueprintLibrary::ListDeviceTakes(BadPort));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureManagerDeviceDownloadRejectsInvalidRequestTest,
	"CaptureManager.Scripting.Device.Operations.DownloadDeviceTakesRejectsInvalidRequest", DeviceOperationsTestFlags)
bool FCaptureManagerDeviceDownloadRejectsInvalidRequestTest::RunTest(const FString& Parameters)
{
	{
		FCaptureManagerBatchDownloadRequest Request = MakeValidRequest();
		Request.Endpoint.IpAddress = TEXT("300.1.1.1");
		TestRejected(*this, TEXT("Invalid endpoint"), UCaptureManagerDeviceBlueprintLibrary::DownloadDeviceTakes(Request));
	}
	{
		FCaptureManagerBatchDownloadRequest Request = MakeValidRequest();
		Request.TakeNames.Reset();
		TestRejected(*this, TEXT("No takes"), UCaptureManagerDeviceBlueprintLibrary::DownloadDeviceTakes(Request));
	}
	{
		FCaptureManagerBatchDownloadRequest Request = MakeValidRequest();
		Request.DownloadRootDirectory.Reset();
		TestRejected(*this, TEXT("No root"), UCaptureManagerDeviceBlueprintLibrary::DownloadDeviceTakes(Request));
	}
	{
		FCaptureManagerBatchDownloadRequest Request = MakeValidRequest();
		Request.DownloadRootDirectory = TEXT("Footage/Takes");
		TestRejected(*this, TEXT("Relative root"), UCaptureManagerDeviceBlueprintLibrary::DownloadDeviceTakes(Request));
	}
	{
		FCaptureManagerBatchDownloadRequest Request = MakeValidRequest();
		Request.ConnectionTimeoutSeconds = 0;
		TestRejected(*this, TEXT("Zero timeout"), UCaptureManagerDeviceBlueprintLibrary::DownloadDeviceTakes(Request));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureManagerDeviceResultCancelAndProgressTest,
	"CaptureManager.Scripting.Device.Operations.ResultCancelAndProgress", DeviceOperationsTestFlags)
bool FCaptureManagerDeviceResultCancelAndProgressTest::RunTest(const FString& Parameters)
{
	UCaptureManagerDeviceDownloadAsyncResult* Result = NewObject<UCaptureManagerDeviceDownloadAsyncResult>();

	TestEqual(TEXT("Progress unknown at first"), Result->GetProgress(), -1.0f);
	Result->GetProgressState()->Raise(0.4f);
	Result->GetProgressState()->Raise(0.2f);
	TestEqual(TEXT("Raise ignores lower values"), Result->GetProgress(), 0.4f);
	Result->GetProgressState()->Set(2.0f);
	TestEqual(TEXT("Clamped to 1"), Result->GetProgress(), 1.0f);

	TestFalse(TEXT("Not canceled at first"), Result->ShouldCancel());
	Result->Cancel();
	TestTrue(TEXT("Cancel() is observed"), Result->ShouldCancel());

	Result->Start();
	TestTrue(TEXT("Rooted by Start"), Result->IsRooted());
	Result->Finish();
	Result->Finish();
	TestFalse(TEXT("Unrooted by Finish, idempotent"), Result->IsRooted());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureManagerDeviceResultEndWorkAndCancelHandlerTest,
	"CaptureManager.Scripting.Device.Operations.ResultEndWorkAndCancelHandler", DeviceOperationsTestFlags)
bool FCaptureManagerDeviceResultEndWorkAndCancelHandlerTest::RunTest(const FString& Parameters)
{
	UCaptureManagerDeviceDownloadAsyncResult* Result = NewObject<UCaptureManagerDeviceDownloadAsyncResult>();

	int32 HandlerCalls = 0;
	Result->SetCancelHandler([&HandlerCalls]() { ++HandlerCalls; });
	Result->Start();
	TestTrue(TEXT("Tracked for exit once started"), Result->IsTrackedForExit());

	// The worker ends the tracking itself; the game-thread continuation that settles the result comes later.
	std::atomic<bool> bEndedOnWorker = false;
	UE::Tasks::FTask Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Result, &bEndedOnWorker]()
	{
		bEndedOnWorker = !IsInGameThread();
		Result->EndWork();
	});

	// Not Wait(), which may run the task here, on the game thread.
	while (!Worker.IsCompleted())
	{
		FPlatformProcess::Sleep(0.001f);
	}

	TestTrue(TEXT("EndWork ran on a worker"), bEndedOnWorker.load());
	TestFalse(TEXT("No longer tracked for exit after EndWork"), Result->IsTrackedForExit());
	TestTrue(TEXT("Still rooted after EndWork, until Finish"), Result->IsRooted());

	Result->Cancel();
	Result->Cancel();
	TestEqual(TEXT("Cancel() calls the handler each time"), HandlerCalls, 2);
	TestTrue(TEXT("Cancel() is observed"), Result->ShouldCancel());

	Result->Finish();
	TestFalse(TEXT("Unrooted by Finish after EndWork"), Result->IsRooted());

	Result->Cancel();
	TestEqual(TEXT("Finish() drops the handler"), HandlerCalls, 2);
	return true;
}

#endif
