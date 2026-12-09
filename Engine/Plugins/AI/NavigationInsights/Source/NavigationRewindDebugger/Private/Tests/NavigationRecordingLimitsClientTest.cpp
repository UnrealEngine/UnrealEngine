// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRecordingControl.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingLimitsClientTest,
	"System.Navigation.Insights.Editor.RecordingControl.LimitsOrdering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingLimitsClientTest::RunTest(const FString& Parameters)
{
	double Time = 0.;
	TArray<FNavigationPolygonRecordingRequestMessage> Requests;
	FNavigationPolygonControlClient Client(
		[&Time]()
		{
			return Time;
		},
		[&Requests](const FNavigationPolygonRecordingRequestMessage& Request)
		{
			Requests.Add(Request);
		});
	const FGuid InstanceId = FGuid::NewGuid();
	Client.TransportChanged(true);
	Client.Select(InstanceId);
	if (!TestEqual(TEXT("Selection sends one bootstrap request"), Requests.Num(), 1))
	{
		return false;
	}

	FNavigationPolygonRecordingStatusMessage Status;
	Status.RequestId = Requests.Last().RequestId;
	Status.InstanceId = InstanceId;
	Status.RuntimeId = FGuid::NewGuid();
	Status.SessionId = FGuid::NewGuid();
	Status.StateRevision = 1;
	Status.Result = ENavigationPolygonRecordingResult::Accepted;
	Status.Reason = ENavigationPolygonRecordingReason::None;
	Status.bChannelAvailable = true;
	Status.bRecordingStarted = true;
	Client.Receive(Status, Client.GetGeneration());
	Client.SetRecordingLimits(3, 4096);
	TestTrue(TEXT("Polygon enable is accepted"), Client.SetDesired(true));
	if (!TestEqual(TEXT("Enable sends its mutation"), Requests.Num(), 2))
	{
		return false;
	}

	const FNavigationPolygonRecordingRequestMessage First = Requests.Last();
	TestTrue(TEXT("Enable carries editor limits"), First.bSetRecordingLimits);
	TestEqual(TEXT("Enable carries requested area"), First.PolygonWindowTiles, 3);
	TestEqual(TEXT("Enable carries requested bandwidth"), First.PolygonBytesPerSecond, 4096);

	Client.SetRecordingLimits(7, 8192);
	Time = 1.;
	Client.Tick();
	TestEqual(TEXT("Pending mutation retries on its cadence"), Requests.Num(), 3);
	TestEqual(TEXT("Retry preserves its mutation sequence"), Requests.Last().MutationSequence,
		First.MutationSequence);
	TestEqual(TEXT("Retry preserves original area payload"), Requests.Last().PolygonWindowTiles, 3);
	Status.RequestId = First.RequestId;
	Status.StateRevision = 2;
	Status.bDesiredEnabled = true;
	Status.bChannelEnabled = true;
	Status.PolygonWindowTiles = 3;
	Status.PolygonBytesPerSecond = 4096;
	Client.Receive(Status, Client.GetGeneration());
	if (!TestEqual(TEXT("Pending response releases the newest preference"), Requests.Num(), 4))
	{
		return false;
	}

	TestTrue(TEXT("Changed limits preserve enabled preference"), Requests.Last().bEnabled);
	TestTrue(TEXT("Changed limits use a newer sequence"), Requests.Last().MutationSequence > First.MutationSequence);
	TestEqual(TEXT("Latest area is sent after the pending response"), Requests.Last().PolygonWindowTiles, 7);
	TestEqual(TEXT("Latest bandwidth is sent after the pending response"), Requests.Last().PolygonBytesPerSecond, 8192);
	Client.Shutdown();

	return !HasAnyErrors();
}

#endif
