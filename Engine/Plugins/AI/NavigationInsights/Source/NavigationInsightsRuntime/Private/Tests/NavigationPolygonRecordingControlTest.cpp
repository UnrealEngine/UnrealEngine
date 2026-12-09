// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPolygonRecordingControl.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "CoreGlobals.h"
#include "Containers/Array.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "EngineDefines.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Vector.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationDebugObserver.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationPolygonRecordingLocalControl.h"
#include "NavigationSystem.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationDebugRecordQueue.h"
#include "NavMesh/NavigationTileDebug.h"
#include "ObjectTraceDefines.h"
#include "RHIShaderPlatform.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

#if WITH_RECAST
#include "NavMesh/RecastNavMesh.h"
#endif

#if WITH_NAVIGATION_INSIGHTS_REWIND
#include "IMessagingModule.h"
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "RemoteSessionsManager.h"
#endif

namespace UE::Navigation::Private
{
	struct FPolygonControlFixture
	{
		FGuid RuntimeId = FGuid::NewGuid();
		FPolygonRecordingIdentity Identity{FGuid::NewGuid(), FGuid::NewGuid()};
		FPolygonRecordingChannel Channel{true, false};
		int32 ToggleCount = 0;
		bool bApply = true;
		bool bSupported = true;
		FGuid ControlClientId = FGuid::NewGuid();
		uint64 MutationSequence = 0;

		FPolygonRecordingOperations MakeOperations(bool bUseViewerState = false)
		{
			FPolygonRecordingOperations Operations;
			Operations.RuntimeId = RuntimeId;
			Operations.GetIdentity = [this]()
			{
				return Identity;
			};
			Operations.ReadChannel = [this]()
			{
				return Channel;
			};
			Operations.ToggleChannel = [this](bool bEnabled)
			{
				++ToggleCount;
				if (bApply)
				{
					Channel.bEnabled = bEnabled;
				}
			};
			Operations.bRecordingSupported = bSupported;
			if (bUseViewerState)
			{
				Operations.CloseViewerWindows = CloseNavigationViewerWindows;
				Operations.ClearEditorViewpoints = ClearNavigationEditorViewpoints;
			}
			else
			{
				Operations.CloseViewerWindows = []()
				{
				};
				Operations.ClearEditorViewpoints = []()
				{
				};
			}

			return Operations;
		}

		FNavigationPolygonRecordingRequestMessage Request(bool bEnabled = true)
		{
			FNavigationPolygonRecordingRequestMessage Message;
			Message.RequestId = FGuid::NewGuid();
			Message.SessionId = Identity.SessionId;
			Message.InstanceId = Identity.InstanceId;
			Message.RuntimeId = RuntimeId;
			Message.bEnabled = bEnabled;
			Message.ControlClientId = ControlClientId;
			Message.MutationSequence = ++MutationSequence;

			return Message;
		}

		FNavigationPolygonRecordingViewpointMessage Viewpoint(
			const FGuid& EditorInstanceId = FGuid::NewGuid(), const FVector& Location = FVector(100., 200., 300.)) const
		{
			FNavigationPolygonRecordingViewpointMessage Message;
			Message.SessionId = Identity.SessionId;
			Message.InstanceId = Identity.InstanceId;
			Message.RuntimeId = RuntimeId;
			Message.EditorInstanceId = EditorInstanceId;
			Message.Location = Location;
			Message.LifetimeSeconds = 10.f;

			return Message;
		}
	};

	/** Isolates local dispatch without changing the process feature registry; restores owned channel changes. */
	struct FLocalPolygonControlFixture
	{
		FPolygonControlFixture Runtime;
		TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control;
		FNavigationPolygonRecordingExtension Extension;
		bool bWasEventsChannelEnabled = IsNavigationEventsChannelEnabled();
		bool bWasPathfindingChannelEnabled = IsNavigationPathfindingEnabled();

		FLocalPolygonControlFixture(bool bUseViewerState = false)
			: Control(MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Runtime.MakeOperations(bUseViewerState)))
			, Extension(Control)
		{
		}

		~FLocalPolygonControlFixture()
		{
			Extension.Shutdown();
			ToggleNavigationEventsChannel(bWasEventsChannelEnabled);
			ToggleNavigationPathfindingChannel(bWasPathfindingChannelEnabled);
		}

		FNavigationPolygonRecordingStatusMessage ApplyRequest(const FNavigationPolygonRecordingRequestMessage& Request)
		{
			return UE::NavigationInsights::Private::ApplyPolygonRecordingRequestToExtension(Request, &Extension);
		}
	};

	template <typename T>
	T RoundTrip(T Source)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FObjectAndNameAsStringProxyArchive SaveArchive(Writer, false);
		T::StaticStruct()->SerializeItem(SaveArchive, &Source, nullptr);
		FMemoryReader Reader(Bytes);
		FObjectAndNameAsStringProxyArchive LoadArchive(Reader, false);
		T Result;
		T::StaticStruct()->SerializeItem(LoadArchive, &Result, nullptr);

		return Result;
	}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonMutationOrderingTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.DelayedMutationRetry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonMutationOrderingTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
	Control.RecordingStarted();
	const int32 InitialToggles = Fixture.ToggleCount;
	FNavigationPolygonRecordingRequestMessage Invalid = Fixture.Request();
	Invalid.ControlClientId.Invalidate();
	TestEqual(TEXT("Mutations require a control identity"),
		Control.HandleLocalRequest(Invalid).Status.Reason, ENavigationPolygonRecordingReason::InvalidMutation);
	Invalid.ControlClientId = Fixture.ControlClientId;
	Invalid.MutationSequence = 0;
	TestEqual(TEXT("Mutations require a nonzero sequence"),
		Control.HandleLocalRequest(Invalid).Status.Reason, ENavigationPolygonRecordingReason::InvalidMutation);
	TestEqual(TEXT("Malformed mutations cannot toggle the channel"), Fixture.ToggleCount, InitialToggles);
	FNavigationPolygonRecordingRequestMessage Enable = Fixture.Request(true);
	Enable.ControlClientId = FGuid::NewGuid();
	Enable.MutationSequence = 1;
	Control.HandleLocalRequest(Enable);
	TestTrue(TEXT("First mutation enables recording"), Fixture.Channel.bEnabled);
	FNavigationPolygonRecordingRequestMessage Disable = Fixture.Request(false);
	Disable.ControlClientId = Enable.ControlClientId;
	Disable.MutationSequence = 2;
	Control.HandleLocalRequest(Disable);
	const int32 Toggles = Fixture.ToggleCount;
	const FPolygonRecordingPublication Delayed = Control.HandleLocalRequest(Enable);
	TestFalse(TEXT("An older retry cannot override the newer preference"), Delayed.Status.bDesiredEnabled);
	TestFalse(TEXT("An older retry cannot enable the channel"), Fixture.Channel.bEnabled);
	TestEqual(TEXT("Retry performs no channel mutation"), Fixture.ToggleCount, Toggles);
	Control.HandleLocalRequest(Disable);
	TestEqual(TEXT("A duplicate latest mutation is also idempotent"), Fixture.ToggleCount, Toggles);
	Enable.ControlClientId = FGuid::NewGuid();
	Control.HandleLocalRequest(Enable);
	TestTrue(TEXT("Another control client has an independent sequence"), Fixture.Channel.bEnabled);
	for (int32 ClientIndex = 0; ClientIndex < 254; ++ClientIndex)
	{
		FNavigationPolygonRecordingRequestMessage Request = Fixture.Request(false);
		Request.ControlClientId = FGuid::NewGuid();
		Request.MutationSequence = 1;
		TestEqual(TEXT("New clients fit the bounded admission table"),
			Control.HandleLocalRequest(Request).Status.Result, ENavigationPolygonRecordingResult::Accepted);
	}
	FNavigationPolygonRecordingRequestMessage Excess = Fixture.Request(true);
	Excess.ControlClientId = FGuid::NewGuid();
	Excess.MutationSequence = 1;
	const FPolygonRecordingPublication Rotation = Control.HandleLocalRequest(Excess);
	TestEqual(TEXT("Capacity publishes a fresh replay epoch"), Rotation.Status.ControlEpoch, uint64(1));
	TestEqual(TEXT("The rotating request must retry in that epoch"),
		Rotation.Status.Reason, ENavigationPolygonRecordingReason::ControlCapacity);
	Excess.ControlEpoch = Rotation.Status.ControlEpoch;
	TestEqual(TEXT("Client 257 becomes usable after refreshing its epoch"),
		Control.HandleLocalRequest(Excess).Status.Result, ENavigationPolygonRecordingResult::Accepted);
	Disable.MutationSequence = 3;
	TestEqual(TEXT("An evicted client's delayed mutation is rejected"),
		Control.HandleLocalRequest(Disable).Status.Result, ENavigationPolygonRecordingResult::Rejected);
	Disable.ControlEpoch = Rotation.Status.ControlEpoch;
	TestEqual(TEXT("An existing client remains usable after refreshing its epoch"),
		Control.HandleLocalRequest(Disable).Status.Result, ENavigationPolygonRecordingResult::Accepted);
	Enable.ControlClientId = Disable.ControlClientId;
	Enable.ControlEpoch = Disable.ControlEpoch;
	TestTrue(TEXT("The older mutation has the admitted client's current epoch"),
		Enable.MutationSequence < Disable.MutationSequence); //-V547
	TestFalse(TEXT("Capacity cannot evict the admitted client's retry protection"),
		Control.HandleLocalRequest(Enable).Status.bDesiredEnabled);
	for (int32 ClientIndex = 0; ClientIndex < 255; ++ClientIndex)
	{
		FNavigationPolygonRecordingRequestMessage Request = Fixture.Request(false);
		Request.ControlClientId = FGuid::NewGuid();
		Request.ControlEpoch = Rotation.Status.ControlEpoch;
		const FPolygonRecordingPublication Reply = Control.HandleLocalRequest(Request);
		if (ClientIndex < 254)
		{
			TestEqual(TEXT("The next epoch admits a bounded fresh client set"), Reply.Status.Result,
				ENavigationPolygonRecordingResult::Accepted);
		}
		else
		{
			TestEqual(TEXT("The replay table can rotate repeatedly"), Reply.Status.ControlEpoch, uint64(2));
		}
	}

	TestEqual(TEXT("A delayed epoch-one mutation remains rejected after another rotation"),
		Control.HandleLocalRequest(Excess).Status.Result, ENavigationPolygonRecordingResult::Rejected);

	Control.Shutdown();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonLocalRequestTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.LocalApplicationIdentityAndUnavailable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonLocalRequestTest::RunTest(const FString& Parameters)
{
	if (FTraceAuxiliary::IsConnected())
	{
		AddInfo(TEXT("An active trace owns the channels; isolated local dispatch is skipped."));
		return true;
	}

	Private::FLocalPolygonControlFixture Fixture;
	TestTrue(TEXT("Local fixture uses valid process identities"),
		Fixture.Runtime.Identity.SessionId.IsValid() && Fixture.Runtime.Identity.InstanceId.IsValid());
	FNavigationPolygonRecordingRequestMessage Request = Fixture.Runtime.Request();
	const FNavigationPolygonRecordingStatusMessage Armed =
		Fixture.ApplyRequest(Request);
	TestEqual(TEXT("Local dispatch works before any endpoint exists"), Armed.Result,
		ENavigationPolygonRecordingResult::Accepted);
	TestEqual(TEXT("Local arming uses existing ordering"), Armed.Reason,
		ENavigationPolygonRecordingReason::AwaitingRecording);
	TestFalse(TEXT("Local idle arming cannot enable the channel"), Fixture.Runtime.Channel.bEnabled);
	Fixture.Extension.Clear();
	Fixture.Extension.RecordingStarted();
	TestTrue(TEXT("The same extension applies the local preference"), Fixture.Runtime.Channel.bEnabled);
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	TestTrue(TEXT("Recording start enables state rows independently of polygons"), IsNavigationEventsChannelEnabled());
#endif
	for (bool bQuery : {false, true})
	{
		for (bool bSession : {false, true})
		{
			for (const FGuid& Invalid : {FGuid(), FGuid::NewGuid()})
			{
				Request = Fixture.Runtime.Request(false);
				Request.bSetEnabled = !bQuery;
				if (bSession)
				{
					Request.SessionId = Invalid;
				}
				else
				{
					Request.InstanceId = Invalid;
				}

				const FNavigationPolygonRecordingStatusMessage Rejected =
					Fixture.ApplyRequest(Request);
				TestEqual(TEXT("Local status requests and mutations require both exact identities"), Rejected.Reason,
					ENavigationPolygonRecordingReason::IdentityMismatch);
				TestEqual(TEXT("Rejection echoes request correlation"), Rejected.RequestId, Request.RequestId);
				TestEqual(TEXT("Rejection reports process session"), Rejected.SessionId, Fixture.Runtime.Identity.SessionId);
				TestEqual(TEXT("Rejection reports process instance"), Rejected.InstanceId, Fixture.Runtime.Identity.InstanceId);
				TestTrue(TEXT("Rejected requests preserve the preference and channel"),
					Rejected.bDesiredEnabled && Fixture.Runtime.Channel.bEnabled);
			}
		}
	}

	Request = Fixture.Runtime.Request(false);
	Request.bSetEnabled = false;
	const FNavigationPolygonRecordingStatusMessage Query =
		Fixture.ApplyRequest(Request);
	TestEqual(TEXT("Matching local status request is accepted"), Query.Result, ENavigationPolygonRecordingResult::Accepted);
	TestTrue(TEXT("Read-only local status request retains preference"), Query.bDesiredEnabled);
	Request.bSetEnabled = true;
	const FNavigationPolygonRecordingStatusMessage Disabled =
		Fixture.ApplyRequest(Request);
	TestFalse(TEXT("Active local disable immediately changes the same channel"), Fixture.Runtime.Channel.bEnabled);
	TestFalse(TEXT("Active local disable reports actual off"), Disabled.bChannelEnabled);
	Fixture.Extension.Shutdown();
	const FNavigationPolygonRecordingStatusMessage Retired =
		Fixture.ApplyRequest(Request);
	TestEqual(TEXT("A retired control is unavailable"), Retired.Result, ENavigationPolygonRecordingResult::Unavailable);
	const FNavigationPolygonRecordingStatusMessage Absent =
		UE::NavigationInsights::Private::ApplyPolygonRecordingRequestToExtension(Request, nullptr);
	TestEqual(TEXT("No control is unavailable without loading or creating one"), Absent.Result,
		ENavigationPolygonRecordingResult::Unavailable);
	TestEqual(TEXT("No control explains missing recording"), Absent.Reason,
		ENavigationPolygonRecordingReason::RecordingUnavailable);
	TestEqual(TEXT("No control retains request correlation"), Absent.RequestId, Request.RequestId);
	TestEqual(TEXT("No control identifies the process session"), Absent.SessionId, FApp::GetSessionId());
	TestEqual(TEXT("No control identifies the process instance"), Absent.InstanceId, FApp::GetInstanceId());

	return !HasAnyErrors();
}

	struct FLocalPolygonStatuses
	{
		TArray<FNavigationPolygonRecordingStatusMessage> Statuses;
		bool bAllGameThread = true;
		bool bReentered = false;
	};

	class FLocalPolygonStatusCommand : public IAutomationLatentCommand
	{
	public:
		explicit FLocalPolygonStatusCommand(FAutomationTestBase& InTest)
			: Test(InTest)
			, Replies(MakeShared<FLocalPolygonStatuses, ESPMode::ThreadSafe>())
		{
			Handle = UE::NavigationInsights::OnLocalPolygonRecordingStatus().AddLambda(
				[WeakReplies = Replies.ToWeakPtr(), Identity = Fixture.Runtime.Identity, Extension = &Fixture.Extension](
					const FNavigationPolygonRecordingStatusMessage& Status)
				{
					const TSharedPtr<FLocalPolygonStatuses, ESPMode::ThreadSafe> Pinned = WeakReplies.Pin();
					if (!Pinned || Status.SessionId != Identity.SessionId || Status.InstanceId != Identity.InstanceId)
					{
						return;
					}

					Pinned->bAllGameThread &= IsInGameThread();
					Pinned->Statuses.Add(Status);
					if (Status.bRecordingStarted && !Pinned->bReentered)
					{
						Pinned->bReentered = true;
						FNavigationPolygonRecordingRequestMessage Query;
						Query.RequestId = FGuid::NewGuid();
						Query.SessionId = Identity.SessionId;
						Query.InstanceId = Identity.InstanceId;
						Query.bSetEnabled = false;
						UE::NavigationInsights::Private::ApplyPolygonRecordingRequestToExtension(Query, Extension);
					}
				});
		}

		virtual ~FLocalPolygonStatusCommand() override
		{
			UE::NavigationInsights::OnLocalPolygonRecordingStatus().Remove(Handle);
		}

		virtual bool Update() override
		{
			if (Stage == 0)
			{
				Fixture.ApplyRequest(Fixture.Runtime.Request(false));
				Fixture.Extension.Clear();
				Latest = Fixture.Runtime.Request();
				Fixture.ApplyRequest(Latest);
				TFuture<bool> Started = Async(EAsyncExecution::ThreadPool, [&Extension = Fixture.Extension]()
					{
						Extension.RecordingStarted();

						return !IsInGameThread();
					});
				Test.TestTrue(TEXT("Start hook runs on a worker thread"), Started.Get());
				Deadline = FPlatformTime::Seconds() + 5.;
				Stage = 1;

				return false;
			}

			for (const FNavigationPolygonRecordingStatusMessage& Status : Replies->Statuses)
			{
				if (Status.RequestId != Latest.RequestId)
				{
					continue;
				}

				if (Stage == 1 && Status.bRecordingStarted)
				{
					Test.TestTrue(TEXT("No-bus start publishes the latest desired and actual state"),
						Status.bDesiredEnabled && Status.bChannelEnabled);
					Test.TestTrue(TEXT("All local snapshots arrive on the game thread"), Replies->bAllGameThread);
					Test.TestTrue(TEXT("Local status callbacks can request status from the same control"), Replies->bReentered);
					StartedRevision = Status.StateRevision;
					Fixture.Extension.RecordingStopped();
					Stage = 2;

					return false;
				}

				if (Stage == 2 && !Status.bRecordingStarted && Status.StateRevision > StartedRevision)
				{
					Test.TestTrue(TEXT("No-bus stop retains the desired preference"), Status.bDesiredEnabled);
					Test.TestFalse(TEXT("No-bus stop reports the disabled channel"), Status.bChannelEnabled);
					Test.TestTrue(TEXT("Stop notification runs on the game thread"), Replies->bAllGameThread);
					StartedRevision = Status.StateRevision;
					Fixture.Extension.RecordingStopped();
					Fixture.Runtime.Channel.bEnabled = true;
					Stage = 3;

					return false;
				}
				if (Stage == 3 && !Status.bRecordingStarted && Status.StateRevision > StartedRevision)
				{
					Test.TestTrue(TEXT("Stop delivery reads the channel after runtime baseline restoration"), Status.bChannelEnabled);

					return true;
				}

				if (Status.bRecordingStarted)
				{
					StartedRevision = FMath::Max(StartedRevision, Status.StateRevision);
				}
			}

			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(TEXT("Local start/stop status was not published without a bus before the deadline."));

				return true;
			}

			return false;
		}

	private:
		FAutomationTestBase& Test;
		FLocalPolygonControlFixture Fixture;
		TSharedRef<FLocalPolygonStatuses, ESPMode::ThreadSafe> Replies;
		FDelegateHandle Handle;
		FNavigationPolygonRecordingRequestMessage Latest;
		uint64 StartedRevision = 0;
		double Deadline = 0.;
		int32 Stage = 0;
	};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonLocalStatusTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.LocalStatusStartedLatestDesiredGameThread",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonLocalStatusTest::RunTest(const FString& Parameters)
{
	if (FTraceAuxiliary::IsConnected())
	{
		AddInfo(TEXT("An active trace owns the channels; isolated status publication is skipped."));
		return true;
	}

	ADD_LATENT_AUTOMATION_COMMAND(Private::FLocalPolygonStatusCommand(*this));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonMessagesTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.ReflectedRoundTrip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonMessagesTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	for (bool bEnabled : {false, true})
	{
		for (bool bSetEnabled : {false, true})
		{
			FNavigationPolygonRecordingRequestMessage Request = Fixture.Request(bEnabled);
			Request.bSetEnabled = bSetEnabled;
			const FNavigationPolygonRecordingRequestMessage Copy = Private::RoundTrip(Request);
			TestEqual(TEXT("Request GUID survives reflection"), Copy.RequestId, Request.RequestId);
			TestEqual(TEXT("Session GUID survives reflection"), Copy.SessionId, Request.SessionId);
			TestEqual(TEXT("Instance GUID survives reflection"), Copy.InstanceId, Request.InstanceId);
			TestEqual(TEXT("Runtime GUID survives reflection"), Copy.RuntimeId, Request.RuntimeId);
			TestEqual(TEXT("Operation survives reflection"), Copy.bSetEnabled, bSetEnabled);
			TestEqual(TEXT("Preference survives reflection"), Copy.bEnabled, bEnabled);
		}
	}

	for (uint8 Result = 0; Result <= uint8(ENavigationPolygonRecordingResult::Unavailable); ++Result)
	{
		for (uint8 Reason = 0; Reason <= uint8(ENavigationPolygonRecordingReason::SessionReset); ++Reason)
		{
			for (uint8 Bits = 0; Bits < 16; ++Bits)
			{
				FNavigationPolygonRecordingStatusMessage Status;
				Status.RequestId = FGuid::NewGuid();
				Status.SessionId = Fixture.Identity.SessionId;
				Status.InstanceId = Fixture.Identity.InstanceId;
				Status.StateRevision = (uint64(1) << 53) + Bits;
				Status.Result = ENavigationPolygonRecordingResult(Result);
				Status.Reason = ENavigationPolygonRecordingReason(Reason);
				Status.bDesiredEnabled = (Bits & 1) != 0;
				Status.bChannelAvailable = (Bits & 2) != 0;
				Status.bChannelEnabled = (Bits & 4) != 0;
				Status.bRecordingStarted = (Bits & 8) != 0;
				const FNavigationPolygonRecordingStatusMessage Copy = Private::RoundTrip(Status);
				TestEqual(TEXT("Status GUID survives reflection"), Copy.RequestId, Status.RequestId);
				TestEqual(TEXT("Status session survives reflection"), Copy.SessionId, Status.SessionId);
				TestEqual(TEXT("Status instance survives reflection"), Copy.InstanceId, Status.InstanceId);
				TestEqual(TEXT("Full uint64 revision survives reflection"), Copy.StateRevision, Status.StateRevision);
				TestEqual(TEXT("Result survives reflection"), uint8(Copy.Result), Result);
				TestEqual(TEXT("Reason survives reflection"), uint8(Copy.Reason), Reason);
				TestEqual(TEXT("Desired flag survives reflection"), Copy.bDesiredEnabled, Status.bDesiredEnabled);
				TestEqual(TEXT("Available flag survives reflection"), Copy.bChannelAvailable, Status.bChannelAvailable);
				TestEqual(TEXT("Actual flag survives reflection"), Copy.bChannelEnabled, Status.bChannelEnabled);
				TestEqual(TEXT("Started flag survives reflection"), Copy.bRecordingStarted, Status.bRecordingStarted);
			}
		}
	}

	const FNavigationPolygonRecordingViewpointMessage Viewpoint =
		Fixture.Viewpoint(FGuid::NewGuid(), FVector(-123456.25, 0.5, 9876543.125));
	const FNavigationPolygonRecordingViewpointMessage ViewpointCopy = Private::RoundTrip(Viewpoint);
	TestEqual(TEXT("Viewpoint session survives reflection"), ViewpointCopy.SessionId, Viewpoint.SessionId);
	TestEqual(TEXT("Viewpoint instance survives reflection"), ViewpointCopy.InstanceId, Viewpoint.InstanceId);
	TestEqual(TEXT("Viewpoint runtime survives reflection"), ViewpointCopy.RuntimeId, Viewpoint.RuntimeId);
	TestEqual(TEXT("Viewpoint editor survives reflection"), ViewpointCopy.EditorInstanceId, Viewpoint.EditorInstanceId);
	TestEqual(TEXT("Viewpoint location survives reflection exactly"), ViewpointCopy.Location, Viewpoint.Location);
	TestEqual(TEXT("Viewpoint lifetime survives reflection"), ViewpointCopy.LifetimeSeconds, Viewpoint.LifetimeSeconds);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonIdentityTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.IdentityAndQueryCorrelation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonIdentityTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
	FPolygonControlFixture OtherFixture;
	OtherFixture.Identity = Fixture.Identity;
	FNavigationPolygonRecordingControl OtherControl(OtherFixture.MakeOperations());
	FNavigationPolygonRecordingControl TargetedControl(Fixture.MakeOperations());
	const FNavigationPolygonRecordingRequestMessage Targeted = Fixture.Request();
	TestEqual(TEXT("A mutation targets the selected runtime"), TargetedControl.HandleRequest(Targeted, 0).Status.Result,
		ENavigationPolygonRecordingResult::Accepted);
	TestEqual(TEXT("Reused application IDs cannot admit another runtime's mutation"),
		OtherControl.HandleRequest(Targeted, 0).Status.Reason,
		ENavigationPolygonRecordingReason::IdentityMismatch);
	TestFalse(TEXT("The other runtime retains no armed preference"),
		OtherControl.EndpointReady().Status.bDesiredEnabled);
	FNavigationPolygonRecordingRequestMessage Request = Fixture.Request();
	const FGuid InvalidIds[] = {FGuid(), FGuid::NewGuid()};
	for (const FGuid& InvalidId : InvalidIds)
	{
		Request = Fixture.Request();
		Request.SessionId = InvalidId;
		const FPolygonRecordingPublication WrongSession = Control.HandleRequest(Request, 0);
		TestEqual(TEXT("Invalid or wrong session rejects mutation"), WrongSession.Status.Reason,
			ENavigationPolygonRecordingReason::IdentityMismatch);
		TestFalse(TEXT("Rejected identity cannot store a preference"), WrongSession.Status.bDesiredEnabled);
		Request = Fixture.Request();
		Request.InstanceId = InvalidId;
		TestEqual(TEXT("Invalid or wrong instance rejects mutation"), Control.HandleRequest(Request, 0).Status.Reason,
			ENavigationPolygonRecordingReason::IdentityMismatch);
	}

	Request = Fixture.Request();
	Request.bSetEnabled = false;
	Request.SessionId.Invalidate();
	const FPolygonRecordingPublication Bootstrap = Control.HandleRequest(Request, 0);
	TestEqual(TEXT("Concrete instance status request bootstraps actual session"), Bootstrap.Status.SessionId, Fixture.Identity.SessionId);
	TestEqual(TEXT("Bootstrap status request is accepted"), Bootstrap.Status.Result, ENavigationPolygonRecordingResult::Accepted);
	TestFalse(TEXT("Pathfind ignores its true enabled field"), Bootstrap.Status.bDesiredEnabled);
	Request.InstanceId.Invalidate();
	TestEqual(TEXT("An aggregate status request cannot bootstrap"), Control.HandleRequest(Request, 0).Status.Reason,
		ENavigationPolygonRecordingReason::IdentityMismatch);

	const FNavigationPolygonRecordingRequestMessage Mutation = Fixture.Request();
	Control.HandleRequest(Mutation, 0);
	Request = Fixture.Request(false);
	Request.bSetEnabled = false;
	const FPolygonRecordingPublication Query = Control.HandleRequest(Request, 0);
	TestEqual(TEXT("Pathfind echoes its own correlation"), Query.Status.RequestId, Request.RequestId);
	TestTrue(TEXT("Pathfind preserves the armed preference"), Query.Status.bDesiredEnabled);
	const FPolygonRecordingPublication Started = Control.RecordingStarted();
	TestEqual(TEXT("Later status retains latest mutation correlation"), Started.Status.RequestId, Mutation.RequestId);
	TestTrue(TEXT("Revisions increase across requests and hooks"), Started.Status.StateRevision > Query.Status.StateRevision);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonViewpointTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.EditorViewpointRulesAndExpiry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonViewpointTest::RunTest(const FString& Parameters)
{
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns the viewpoints; the isolated viewpoint test is skipped."));

		return true;
	}

	ClearNavigationEditorViewpoints();
	ON_SCOPE_EXIT
	{
		ClearNavigationEditorViewpoints();
	};

	FPolygonControlFixture Fixture;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations(true));
	const FGuid Editor = FGuid::NewGuid();
	const double Now = 1000.;
	TestFalse(TEXT("An idle runtime ignores viewpoints"), Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now));
	Control.HandleRequest(Fixture.Request(), 0);
	Control.Clear();
	TestFalse(TEXT("A recording that has not started ignores viewpoints"),
		Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now));
	Control.RecordingStarted();
	TestTrue(TEXT("Polygons record before viewpoints are kept"), Fixture.Channel.bEnabled);
	TestTrue(TEXT("A matching viewpoint is kept while polygons record"),
		Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now));
	TArray<TPair<uint64, FVector>> Viewpoints = GetNavigationEditorViewpoints(Now);
	if (TestEqual(TEXT("One viewpoint is kept"), Viewpoints.Num(), 1))
	{
		TestEqual(TEXT("The viewpoint uses the editor viewer ID"), Viewpoints[0].Key, GetNavigationEditorViewerId(Editor));
		TestEqual(TEXT("The viewpoint keeps its location"), Viewpoints[0].Value, FVector(100., 200., 300.));
	}

	const uint64 EditorViewerId = GetNavigationEditorViewerId(Editor);
	TestTrue(TEXT("Editor viewer IDs cannot match rendered views or object IDs"),
		(EditorViewerId >> 62) == 3);
	TestFalse(TEXT("A viewpoint for a replaced endpoint is ignored"),
		Control.KeepViewpoint(Fixture.Viewpoint(FGuid::NewGuid()), 1, Now));
	for (const FGuid& Invalid : {FGuid(), FGuid::NewGuid()})
	{
		FNavigationPolygonRecordingViewpointMessage Viewpoint = Fixture.Viewpoint(FGuid::NewGuid());
		Viewpoint.SessionId = Invalid;
		TestFalse(TEXT("A wrong or missing session is ignored"), Control.KeepViewpoint(Viewpoint, 0, Now));
		Viewpoint = Fixture.Viewpoint(FGuid::NewGuid());
		Viewpoint.InstanceId = Invalid;
		TestFalse(TEXT("A wrong or missing instance is ignored"), Control.KeepViewpoint(Viewpoint, 0, Now));
		Viewpoint = Fixture.Viewpoint(FGuid::NewGuid());
		Viewpoint.RuntimeId = Invalid;
		TestFalse(TEXT("A wrong or missing runtime is ignored despite matching application IDs"),
			Control.KeepViewpoint(Viewpoint, 0, Now));
	}

	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const double Infinity = std::numeric_limits<double>::infinity();
	for (const double Invalid : {NaN, Infinity, HALF_WORLD_MAX * 2.})
	{
		FNavigationPolygonRecordingViewpointMessage Viewpoint = Fixture.Viewpoint(FGuid::NewGuid());
		Viewpoint.Location.X = Invalid;
		TestFalse(TEXT("A location that is not finite or is outside the world is ignored"),
			Control.KeepViewpoint(Viewpoint, 0, Now));
	}

	for (const float Lifetime : {-1.f, std::numeric_limits<float>::infinity()})
	{
		FNavigationPolygonRecordingViewpointMessage Viewpoint = Fixture.Viewpoint(FGuid::NewGuid());
		Viewpoint.LifetimeSeconds = Lifetime;
		TestFalse(TEXT("A lifetime that is not positive and finite is ignored"), Control.KeepViewpoint(Viewpoint, 0, Now));
	}

	TestFalse(TEXT("An invalid editor is ignored"), Control.KeepViewpoint(Fixture.Viewpoint(FGuid()), 0, Now));
	TestEqual(TEXT("Rejected viewpoints store nothing"), GetNavigationEditorViewpoints(Now).Num(), 1);

	TestTrue(TEXT("The same editor replaces its viewpoint"),
		Control.KeepViewpoint(Fixture.Viewpoint(Editor, FVector(500., 0., 0.)), 0, Now + 5.));
	Viewpoints = GetNavigationEditorViewpoints(Now + 5.);
	if (TestEqual(TEXT("One viewpoint per editor instance"), Viewpoints.Num(), 1))
	{
		TestEqual(TEXT("The newer location replaces the older one"), Viewpoints[0].Value, FVector(500., 0., 0.));
		TestEqual(TEXT("Refreshing an editor preserves its viewer identity"), Viewpoints[0].Key, EditorViewerId);
	}

	TestEqual(TEXT("The refreshed viewpoint outlives the first lifetime"), GetNavigationEditorViewpoints(Now + 14.).Num(), 1);
	TestTrue(TEXT("A viewpoint expires after its lifetime without a newer message"),
		GetNavigationEditorViewpoints(Now + 15.).IsEmpty());
	const FGuid CollidingEditorA(41957, 0, 0, 1);
	const FGuid CollidingEditorB(134332, 0, 0, 1);
	TestEqual(TEXT("The viewer identity regression fixture has colliding legacy hashes"),
		GetTypeHash(CollidingEditorA), GetTypeHash(CollidingEditorB));
	TestTrue(TEXT("A new editor can reuse the released storage"),
		SetNavigationEditorViewpoint(CollidingEditorA, FVector::ZeroVector, 1., Now + 16.));
	TestTrue(TEXT("Different editor lifetimes receive distinct viewer IDs"),
		GetNavigationEditorViewerId(CollidingEditorA) != EditorViewerId);
	TestTrue(TEXT("A second editor is kept separately"),
		SetNavigationEditorViewpoint(CollidingEditorB, FVector::ZeroVector, 1., Now + 16.));
	TestTrue(TEXT("Concurrent editor identities cannot share a viewer window"),
		GetNavigationEditorViewerId(CollidingEditorA) != GetNavigationEditorViewerId(CollidingEditorB));
	GetNavigationEditorViewpoints(Now + 17.);

	FNavigationPolygonRecordingViewpointMessage LongLived = Fixture.Viewpoint(Editor);
	LongLived.LifetimeSeconds = 1000.f;
	Control.KeepViewpoint(LongLived, 0, Now);
	TestEqual(TEXT("The lifetime is capped"), GetNavigationEditorViewpoints(Now + MaxNavigationEditorViewpointLifetime - 1.).Num(), 1);
	TestTrue(TEXT("The capped lifetime expires"), GetNavigationEditorViewpoints(Now + MaxNavigationEditorViewpointLifetime).IsEmpty());

	for (int32 Index = 0; Index < MaxNavigationEditorViewpoints; ++Index)
	{
		TestTrue(TEXT("Editors up to the limit are kept"),
			Control.KeepViewpoint(Fixture.Viewpoint(Index == 0 ? Editor : FGuid::NewGuid()), 0, Now + Index));
	}

	TestFalse(TEXT("An editor past the limit is ignored"), Control.KeepViewpoint(Fixture.Viewpoint(), 0, Now + 8.));
	TestTrue(TEXT("A kept editor can still refresh at the limit"), Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now + 8.));
	TestTrue(TEXT("A new editor is kept once another viewpoint expired"),
		Control.KeepViewpoint(Fixture.Viewpoint(), 0, Now + 11.5));
	TestEqual(TEXT("The kept count stays bounded"), GetNavigationEditorViewpoints(Now + 11.5).Num(), MaxNavigationEditorViewpoints);

	Control.HandleRequest(Fixture.Request(false), 0);
	TestTrue(TEXT("Disabling polygons drops every viewpoint"), GetNavigationEditorViewpoints(Now + 11.5).IsEmpty());
	TestFalse(TEXT("Viewpoints are ignored while polygons are off"),
		Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now + 12.));
	Control.HandleRequest(Fixture.Request(true), 0);
	TestTrue(TEXT("Re-enabled polygons keep viewpoints again"), Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now + 12.));
	Control.RecordingStopped();
	TestTrue(TEXT("Recording stop drops every viewpoint"), GetNavigationEditorViewpoints(Now + 12.).IsEmpty());
	TestFalse(TEXT("Viewpoints are ignored after recording stops"),
		Control.KeepViewpoint(Fixture.Viewpoint(Editor), 0, Now + 12.));

	Private::FLocalPolygonControlFixture Local(true);
	Local.Control->HandleLocalRequest(Local.Runtime.Request());
	Local.Control->Clear();
	Local.Control->RecordingStarted();
	const FNavigationPolygonRecordingViewpointMessage LocalViewpoint = Local.Runtime.Viewpoint(Editor);
	TestTrue(TEXT("The local path keeps a viewpoint without a message bus"),
		Local.Extension.ApplyLocalViewpoint(LocalViewpoint));
	TestEqual(TEXT("The local viewpoint is kept"), GetNavigationEditorViewpoints(FPlatformTime::Seconds()).Num(), 1);
	FNavigationPolygonRecordingViewpointMessage OtherInstance = LocalViewpoint;
	OtherInstance.InstanceId = FGuid::NewGuid();
	TestFalse(TEXT("The local path applies the same identity rule"),
		Local.Extension.ApplyLocalViewpoint(OtherInstance));
	Local.Extension.Shutdown();
	TestTrue(TEXT("Control shutdown drops every viewpoint"), GetNavigationEditorViewpoints(FPlatformTime::Seconds()).IsEmpty());
	TestFalse(TEXT("A retired control ignores local viewpoints"),
		Local.Extension.ApplyLocalViewpoint(LocalViewpoint));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonReadbackTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.UnavailableAndApplyFailed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonReadbackTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	Fixture.Channel.bAvailable = false;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
	const FPolygonRecordingPublication Missing = Control.HandleRequest(Fixture.Request(false), 0);
	TestEqual(TEXT("Absent channel is unavailable, not confirmed off"), Missing.Status.Result,
		ENavigationPolygonRecordingResult::Unavailable);
	TestEqual(TEXT("Absence is explicit"), Missing.Status.Reason, ENavigationPolygonRecordingReason::ChannelUnavailable);
	TestFalse(TEXT("Unavailable channel cannot confirm availability"), Missing.Status.bChannelAvailable);
	TestEqual(TEXT("Absent channel is never toggled"), Fixture.ToggleCount, 0);
	Fixture.Channel.bAvailable = true;
	Fixture.bApply = false;
	Control.RecordingStarted();
	const FPolygonRecordingPublication FailedEnable = Control.HandleRequest(Fixture.Request(), 0);
	TestEqual(TEXT("Final readback rejects failed enable"), FailedEnable.Status.Reason,
		ENavigationPolygonRecordingReason::ApplyFailed);
	TestFalse(TEXT("Failed enable reports actual off"), FailedEnable.Status.bChannelEnabled);
	Fixture.Channel.bEnabled = true;
	const FPolygonRecordingPublication FailedDisable = Control.HandleRequest(Fixture.Request(false), 0);
	TestEqual(TEXT("Final readback rejects failed disable"), FailedDisable.Status.Result,
		ENavigationPolygonRecordingResult::Rejected);
	TestTrue(TEXT("Failed disable reports actual on"), FailedDisable.Status.bChannelEnabled);
	Fixture.bSupported = false;
	FNavigationPolygonRecordingControl Unsupported(Fixture.MakeOperations());
	const FPolygonRecordingPublication Unavailable = Unsupported.HandleRequest(Fixture.Request(), 0);
	TestEqual(TEXT("Response-only builds explain missing recording support"), Unavailable.Status.Reason,
		ENavigationPolygonRecordingReason::RecordingUnavailable);
	TestFalse(TEXT("Unsupported builds cannot arm recording"), Unavailable.Status.bDesiredEnabled);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonIdleArmTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.ManualChannelIdleArm",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonIdleArmTest::RunTest(const FString& Parameters)
{
	for (bool bStarting : {false, true})
	{
		FPolygonControlFixture Fixture;
		Fixture.Channel.bEnabled = true;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		if (bStarting)
		{
			Control.Clear();
		}

		const FNavigationPolygonRecordingRequestMessage Request = Fixture.Request();
		const FPolygonRecordingPublication Armed = Control.HandleRequest(Request, 0);
		TestEqual(TEXT("Arming a manually enabled channel is accepted"), Armed.Status.Result,
			ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("Idle and starting arming await recording"), Armed.Status.Reason,
			ENavigationPolygonRecordingReason::AwaitingRecording);
		TestTrue(TEXT("Arming retains the desired preference"), Armed.Status.bDesiredEnabled);
		TestFalse(TEXT("Arming confirms actual channel off"), Armed.Status.bChannelEnabled);
		TestFalse(TEXT("Arming disables the manually enabled channel"), Fixture.Channel.bEnabled);
		TestEqual(TEXT("Arming applies false once"), Fixture.ToggleCount, 1);
		const FPolygonRecordingPublication Started = Control.RecordingStarted();
		TestTrue(TEXT("Start applies the accepted armed preference"), Started.Status.bChannelEnabled);
		TestEqual(TEXT("Start correlates the accepted arm"), Started.Status.RequestId, Request.RequestId);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonFailedMutationTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.FailedMutationRetention",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonFailedMutationTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const DefaultPolygonsVar = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Recording.RecordPolygonsByDefault"));
	const int32 PreviousDefaultPolygons = DefaultPolygonsVar ? DefaultPolygonsVar->GetInt() : 1;
	ON_SCOPE_EXIT
	{
		if (DefaultPolygonsVar)
		{
			DefaultPolygonsVar->ReplaceCurrentPriorityAndTag(PreviousDefaultPolygons);
		}
	};
	if (DefaultPolygonsVar)
	{
		DefaultPolygonsVar->ReplaceCurrentPriorityAndTag(0);
	}

	for (bool bPriorAccepted : {false, true})
	{
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		FGuid AcceptedRequestId;
		if (bPriorAccepted)
		{
			const FNavigationPolygonRecordingRequestMessage Accepted = Fixture.Request();
			const FPolygonRecordingPublication Armed = Control.HandleRequest(Accepted, 0);
			TestEqual(TEXT("Prior preference is accepted"), Armed.Status.Result,
				ENavigationPolygonRecordingResult::Accepted);
			AcceptedRequestId = Accepted.RequestId;
		}

		Control.RecordingStarted();
		Fixture.bApply = false;
		const FNavigationPolygonRecordingRequestMessage Attempt = Fixture.Request(!bPriorAccepted);
		const FPolygonRecordingPublication Failed = Control.HandleRequest(Attempt, 0);
		TestEqual(TEXT("Failed mutation is rejected"), Failed.Status.Result,
			ENavigationPolygonRecordingResult::Rejected);
		TestEqual(TEXT("Failed mutation explains readback mismatch"), Failed.Status.Reason,
			ENavigationPolygonRecordingReason::ApplyFailed);
		TestEqual(TEXT("Failure echoes the attempted request"), Failed.Status.RequestId, Attempt.RequestId);
		TestEqual(TEXT("Failure reports retained preference"), Failed.Status.bDesiredEnabled, bPriorAccepted);
		TestEqual(TEXT("Failure reports actual channel"), Failed.Status.bChannelEnabled, bPriorAccepted);
		FNavigationPolygonRecordingRequestMessage Query = Fixture.Request();
		Query.bSetEnabled = false;
		const FPolygonRecordingPublication Queried = Control.HandleRequest(Query, 0);
		TestEqual(TEXT("Pathfind echoes its own request"), Queried.Status.RequestId, Query.RequestId);
		TestEqual(TEXT("Pathfind retains accepted preference only"), Queried.Status.bDesiredEnabled, bPriorAccepted);
		TestEqual(TEXT("Pathfind confirms retained actual state"), Queried.Status.bChannelEnabled, bPriorAccepted);
		TestEqual(TEXT("Pathfind sees no rejected preference mismatch"), Queried.Status.Result,
			ENavigationPolygonRecordingResult::Accepted);
		Fixture.bApply = true;
		const int32 BeforeHooks = Fixture.ToggleCount;
		const FPolygonRecordingPublication Stopped = Control.RecordingStopped();
		TestEqual(TEXT("Stop retains accepted correlation only"), Stopped.Status.RequestId, AcceptedRequestId);
		Control.Clear();
		const FPolygonRecordingPublication Started = Control.RecordingStarted();
		TestEqual(TEXT("Start retains accepted correlation only"), Started.Status.RequestId, AcceptedRequestId);
		TestEqual(TEXT("Start cannot apply rejected preference"), Started.Status.bChannelEnabled, bPriorAccepted);
		TestEqual(TEXT("Only accepted ownership allows hook toggles"), Fixture.ToggleCount,
			BeforeHooks + (bPriorAccepted ? 2 : 0));
		TestTrue(TEXT("Revisions increase after rejected requests"),
			Failed.Status.StateRevision < Queried.Status.StateRevision
			&& Queried.Status.StateRevision < Stopped.Status.StateRevision
			&& Stopped.Status.StateRevision < Started.Status.StateRevision);
		const FNavigationPolygonRecordingRequestMessage Retry = Fixture.Request(!bPriorAccepted);
		const FPolygonRecordingPublication Retried = Control.HandleRequest(Retry, 0);
		TestEqual(TEXT("A fresh retry can be accepted"), Retried.Status.Result,
			ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("Retry applies its actual state"), Retried.Status.bChannelEnabled, !bPriorAccepted);
		TestEqual(TEXT("Retry stores its preference"), Retried.Status.bDesiredEnabled, !bPriorAccepted);
		const FPolygonRecordingPublication AfterRetry = Control.RecordingStarted();
		TestEqual(TEXT("Accepted retry owns later correlation"), AfterRetry.Status.RequestId, Retry.RequestId);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonOrderingTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.ClearStartLatestMutation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonOrderingTest::RunTest(const FString& Parameters)
{
	for (bool bBeforeClear : {false, true})
	{
		for (bool bDuringStart : {false, true})
		{
			for (bool bAfterStart : {false, true})
			{
				FPolygonControlFixture Fixture;
				FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
				const FPolygonRecordingPublication Armed = Control.HandleRequest(Fixture.Request(bBeforeClear), 0);
				TestFalse(TEXT("Idle mutation does not enable a channel"), Fixture.Channel.bEnabled);
				if (bBeforeClear)
				{
					TestEqual(TEXT("Idle enable arms a preference"), Armed.Status.Reason,
						ENavigationPolygonRecordingReason::AwaitingRecording);
					TestEqual(TEXT("Idle arming never toggles the channel"), Fixture.ToggleCount, 0);
				}

				Fixture.Channel.bEnabled = false;
				const FPolygonRecordingPublication Cleared = Control.Clear();
				TestEqual(TEXT("Clear preserves preference"), Cleared.Status.bDesiredEnabled, bBeforeClear);
				TestFalse(TEXT("Clear cannot report started"), Cleared.Status.bRecordingStarted);
				const FNavigationPolygonRecordingRequestMessage Latest = Fixture.Request(bDuringStart);
				Control.HandleRequest(Latest, 0);
				TestFalse(TEXT("Failed start without callback never enables"), Fixture.Channel.bEnabled);
				const FPolygonRecordingPublication Started = Control.RecordingStarted();
				TestEqual(TEXT("Connection callback applies latest preference"), Fixture.Channel.bEnabled, bDuringStart);
				TestEqual(TEXT("Connection callback correlates latest mutation"), Started.Status.RequestId, Latest.RequestId);
				TestTrue(TEXT("Connection callback reports started"), Started.Status.bRecordingStarted);
				Control.HandleRequest(Fixture.Request(bAfterStart), 0);
				TestEqual(TEXT("Active mutation applies synchronously"), Fixture.Channel.bEnabled, bAfterStart);
				Control.RecordingStarted();
				TestEqual(TEXT("Repeated callback cannot resurrect stale desired true"), Fixture.Channel.bEnabled, bAfterStart);
			}
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRestartTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.StopRestorationAndRestart",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRestartTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
	Fixture.Channel.bEnabled = true;
	Control.Clear();
	Control.RecordingStarted();
	Control.RecordingStopped();
	TestTrue(TEXT("Hooks leave manual channel control alone before a mutation"), Fixture.Channel.bEnabled);
	TestEqual(TEXT("Manual channel is never toggled by hooks"), Fixture.ToggleCount, 0);
	Fixture.Channel.bEnabled = false;
	Control.HandleRequest(Fixture.Request(), 0);
	Control.Clear();
	Control.RecordingStarted();
	Fixture.Channel.bEnabled = true;
	const FPolygonRecordingPublication Stopped = Control.RecordingStopped();
	TestFalse(TEXT("Stop disables after Rewind restores saved channel state"), Fixture.Channel.bEnabled);
	TestTrue(TEXT("Stop retains desired preference"), Stopped.Status.bDesiredEnabled);
	TestEqual(TEXT("Stopped preference is armed"), Stopped.Status.Reason,
		ENavigationPolygonRecordingReason::AwaitingRecording);
	Control.Clear();
	TestFalse(TEXT("Restart waits for trace connection"), Fixture.Channel.bEnabled);
	const int32 BeforeStart = Fixture.ToggleCount;
	Control.RecordingStarted();
	TestTrue(TEXT("Restart reapplies retained preference"), Fixture.Channel.bEnabled);
	TestEqual(TEXT("Restart applies once per connection callback"), Fixture.ToggleCount, BeforeStart + 1);
	Control.HandleRequest(Fixture.Request(false), 0);
	TestFalse(TEXT("Active disable immediately reads off"), Fixture.Channel.bEnabled);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonStartThreadTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.AnyThreadStartAndFalseOrdering",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonStartThreadTest::RunTest(const FString& Parameters)
{
	if (FTraceAuxiliary::IsConnected() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active trace or pathfinding recorder owns the channels; isolated mutation is skipped."));
		return true;
	}

	FPolygonControlFixture Fixture;
	const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
		MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
	FNavigationPolygonRecordingExtension Extension(Control);
	const bool bWasEventsChannelEnabled = IsNavigationEventsChannelEnabled();
	const bool bWasPathfindingChannelEnabled = IsNavigationPathfindingEnabled();
	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(bWasEventsChannelEnabled);
		ToggleNavigationPathfindingChannel(bWasPathfindingChannelEnabled);
	};
	ToggleNavigationEventsChannel(false);
	ToggleNavigationPathfindingChannel(false);
	for (int32 Iteration = 0; Iteration < 8; ++Iteration)
	{
		Control->HandleRequest(Fixture.Request(), 0);
		Extension.Clear();
		TFuture<bool> Started = Async(EAsyncExecution::ThreadPool, [&Extension]()
			{
				const bool bOnWorkerThread = !IsInGameThread();
				Extension.RecordingStarted();

				return bOnWorkerThread;
			});
		Control->HandleRequest(Fixture.Request(false), 0);
		TestTrue(TEXT("The production extension accepts start from a worker thread"), Started.Get());
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		TestFalse(TEXT("A false ordered before or after connection always wins"), Fixture.Channel.bEnabled);
	}

	Control->HandleRequest(Fixture.Request(), 0);
	TFuture<void> Delayed = Async(EAsyncExecution::ThreadPool, [&Extension]()
	{
		Extension.RecordingStarted();
	});
	Delayed.Get();
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	TestTrue(TEXT("The navigation event channel is enabled before the game thread ticks"), IsNavigationEventsChannelEnabled());
	TestTrue(TEXT("The pathfinding channel is enabled before the game thread ticks"), IsNavigationPathfindingEnabled());
#endif
	TestFalse(TEXT("The polygon control still waits for the game thread"), Fixture.Channel.bEnabled);
	Extension.RecordingStopped();
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestFalse(TEXT("A delayed start cannot re-enable recording after stop"), Fixture.Channel.bEnabled);
	TestFalse(TEXT("Stop restores the extension's disabled event channel"), IsNavigationEventsChannelEnabled());
	TestFalse(TEXT("Stop restores the extension's disabled pathfinding channel"), IsNavigationPathfindingEnabled());
	Extension.Shutdown();
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	for (const bool bEventsEnabled : {false, true})
	{
		for (const bool bPathfindingEnabled : {false, true})
		{
			ToggleNavigationEventsChannel(bEventsEnabled);
			ToggleNavigationPathfindingChannel(bPathfindingEnabled);
			FNavigationPolygonRecordingExtension ChannelExtension(Control);
			ChannelExtension.RecordingStarted();
			TestTrue(TEXT("Start enables the navigation event channel"), IsNavigationEventsChannelEnabled());
			TestTrue(TEXT("Start enables the pathfinding channel"), IsNavigationPathfindingEnabled());
			ChannelExtension.RecordingStopped();
			TestEqual(TEXT("Stop restores the event channel's prior state"), IsNavigationEventsChannelEnabled(), bEventsEnabled);
			TestEqual(TEXT("Stop restores the pathfinding channel's prior state"), IsNavigationPathfindingEnabled(), bPathfindingEnabled);
		}
	}
#endif

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRewindChannelRestoreTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.RewindOwnsChannelRestore",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRewindChannelRestoreTest::RunTest(const FString& Parameters)
{
	if (FTraceAuxiliary::IsConnected() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active trace or pathfinding recorder owns the channels; isolated mutation is skipped."));
		return true;
	}

	const bool bWasEventsChannelEnabled = IsNavigationEventsChannelEnabled();
	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(bWasEventsChannelEnabled);
		ToggleNavigationPathfindingChannel(false);
	};

	FPolygonControlFixture Fixture;
	const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
		MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
	FNavigationPolygonRecordingExtension Extension(Control, EPolygonRecordingChannelOwner::Rewind);

	ToggleNavigationEventsChannel(true);
	ToggleNavigationPathfindingChannel(false);
	Control->HandleRequest(Fixture.Request(), 0);
	Extension.Clear();
	Extension.RecordingStarted();
	TestTrue(TEXT("The extension enables the armed polygon channel"), Fixture.Channel.bEnabled);

	// Rewind applies its saved baseline before notifying the extensions of a stop.
	ToggleNavigationEventsChannel(false);
	ToggleNavigationPathfindingChannel(true);
	Fixture.Channel.bEnabled = true;
	Extension.RecordingStopped();
	TestFalse(TEXT("The stop hook preserves Rewind's disabled event channel"), IsNavigationEventsChannelEnabled());
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	TestTrue(TEXT("The stop hook preserves Rewind's enabled pathfinding channel"), IsNavigationPathfindingEnabled());
#endif
	TestTrue(TEXT("The stop hook preserves Rewind's enabled polygon channel"), Fixture.Channel.bEnabled);
	Extension.Shutdown();
	TestTrue(TEXT("Extension shutdown preserves Rewind's enabled polygon channel"), Fixture.Channel.bEnabled);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonResetTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.ResetAndStaleCallbacks",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonResetTest::RunTest(const FString& Parameters)
{
	FPolygonControlFixture Fixture;
	FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
	const FNavigationPolygonRecordingRequestMessage Mutation = Fixture.Request();
	Control.HandleRequest(Mutation, 0);
	const FPolygonRecordingPublication OldPublication = Control.RecordingStarted();
	Fixture.Identity.SessionId = FGuid::NewGuid();
	const FPolygonRecordingPublication Reset = Control.Clear();
	TestFalse(TEXT("Identity replacement disables controlled channel"), Fixture.Channel.bEnabled);
	TestFalse(TEXT("Identity replacement clears preference"), Reset.Status.bDesiredEnabled);
	TestFalse(TEXT("Identity replacement clears correlation"), Reset.Status.RequestId.IsValid());
	TestFalse(TEXT("Identity replacement invalidates queued publication"), Control.IsPublicationCurrent(OldPublication));
	TestEqual(TEXT("Identity reset is explicit"), Reset.Status.Reason, ENavigationPolygonRecordingReason::SessionReset);
	Control.HandleRequest(Fixture.Request(), 0);
	const FPolygonRecordingPublication BeforeInstance = Control.RecordingStarted();
	Fixture.Identity.InstanceId = FGuid::NewGuid();
	const FPolygonRecordingPublication NewInstance = Control.RecordingStarted();
	TestFalse(TEXT("Real instance replacement invalidates publication"), Control.IsPublicationCurrent(BeforeInstance));
	TestFalse(TEXT("Real instance replacement clears desired preference"), NewInstance.Status.bDesiredEnabled);
	TestFalse(TEXT("Real instance replacement disables the prior controlled channel"), Fixture.Channel.bEnabled);
	Control.HandleRequest(Fixture.Request(), 0);
	const FPolygonRecordingPublication BeforeEndpoint = Control.RecordingStarted();
	const uint64 Endpoint = Control.ReplaceEndpoint();
	TestFalse(TEXT("Endpoint replacement disables controlled channel"), Fixture.Channel.bEnabled);
	TestFalse(TEXT("Old endpoint callback cannot apply"), Control.HandleRequest(Fixture.Request(), 0).bValid);
	TestFalse(TEXT("Old endpoint publication cannot send"), Control.IsPublicationCurrent(BeforeEndpoint));
	FNavigationPolygonRecordingRequestMessage Query = Fixture.Request();
	Query.bSetEnabled = false;
	const FPolygonRecordingPublication Current = Control.HandleRequest(Query, Endpoint);
	TestFalse(TEXT("Endpoint rebuild discards prior preference"), Current.Status.bDesiredEnabled);
	TestTrue(TEXT("Revision survives endpoint rebuild"), Current.Status.StateRevision > BeforeEndpoint.Status.StateRevision);
	Control.HandleRequest(Fixture.Request(), Endpoint);
	const FPolygonRecordingPublication BeforeShutdown = Control.RecordingStarted();
	Control.Shutdown();
	TestFalse(TEXT("Shutdown disables controlled channel"), Fixture.Channel.bEnabled);
	TestFalse(TEXT("Shutdown invalidates publications"), Control.IsPublicationCurrent(BeforeShutdown));
	TestFalse(TEXT("Shutdown invalidates queued mutations"), Control.HandleRequest(Fixture.Request(), Endpoint).bValid);
	Control.RecordingStarted();
	TestFalse(TEXT("Late start callback after shutdown cannot enable"), Fixture.Channel.bEnabled);

	FPolygonControlFixture ArmedFixture;
	FNavigationPolygonRecordingControl ArmedControl(ArmedFixture.MakeOperations());
	ArmedControl.HandleLocalRequest(ArmedFixture.Request());
	const uint64 FirstEndpoint = ArmedControl.ReplaceEndpoint();
	FNavigationPolygonRecordingRequestMessage ArmedQuery = ArmedFixture.Request();
	ArmedQuery.bSetEnabled = false;
	TestTrue(TEXT("First idle endpoint preserves a locally armed preference"),
		ArmedControl.HandleRequest(ArmedQuery, FirstEndpoint).Status.bDesiredEnabled);
	TestFalse(TEXT("An armed preference leaves the channel off until recording starts"), ArmedFixture.Channel.bEnabled);
	TestTrue(TEXT("Recording starts with the preserved preference"), ArmedControl.RecordingStarted().Status.bChannelEnabled);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonQueueDisableTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.MixedQueueDisable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonQueueDisableTest::RunTest(const FString& Parameters)
{
	FNavigationDebugRecordQueue Queue;
	Queue.SetLimits(60., 32, FNavigationDebugRecordQueue::MaximumBytes);
	TArray<FString> ExpectedTexts;
	uint64 RetainedBytes = 0;
	TWeakPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe> DiscardedDelivery;
	for (int32 RecordIndex = 0; RecordIndex < 8; ++RecordIndex)
	{
		FNavigationDebugRecord Record;
		Record.TimeStamp = RecordIndex;
		if (RecordIndex % 2 == 0)
		{
			Record.Kind = ENavigationDebugRecordKind::Polygon;
			Record.Polygon.Data.SetNumZeroed(4096);
			Record.Polygon.ViewerWindowDelivery = MakeShared<
				FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>();
			DiscardedDelivery = Record.Polygon.ViewerWindowDelivery;
		}
		else
		{
			Record.Text = FString::Printf(TEXT("Frame: sequence=%d"), RecordIndex);
			ExpectedTexts.Add(Record.Text);
			RetainedBytes += Record.GetSizeBytes();
		}

		TestTrue(TEXT("Mixed FIFO accepts the control record"), Queue.Enqueue(MoveTemp(Record), 1.));
	}

	FNavigationDebugRecord First;
	TestTrue(TEXT("Control consumes the first polygon before compaction"), Queue.Dequeue(First));
	TestEqual(TEXT("Positive control is a polygon"), First.Kind, ENavigationDebugRecordKind::Polygon);
	Queue.DiscardPolygons();
	TestFalse(TEXT("Discard destroys retained polygon delivery references"), DiscardedDelivery.IsValid());
	TestEqual(TEXT("Only text records remain"), Queue.Num(), ExpectedTexts.Num());
	TestEqual(TEXT("Administrative disable is not an overflow"), Queue.GetDroppedRecords(nullptr), uint64(0));
	FNavigationDebugRecord Extra;
	Extra.Kind = ENavigationDebugRecordKind::Polygon;
	Extra.Polygon.Data.SetNumZeroed(64);
	const uint64 ExtraBytes = Extra.GetSizeBytes();
	Queue.SetLimits(60., 32, RetainedBytes + ExtraBytes - 1);
	TestFalse(TEXT("Retained text still counts toward the exact byte limit for polygons"), Queue.Enqueue(MoveTemp(Extra), 1.));
	Queue.SetLimits(60., 32, RetainedBytes + ExtraBytes);
	TestTrue(TEXT("Discarded polygon bytes no longer consume capacity"), Queue.Enqueue(MoveTemp(Extra), 1.));
	for (const FString& Expected : ExpectedTexts)
	{
		FNavigationDebugRecord Record;
		TestTrue(TEXT("Retained FIFO record can be dispatched"), Queue.Dequeue(Record));
		TestEqual(TEXT("Disabled polygon can never dispatch from the retained queue"), Record.Kind,
			ENavigationDebugRecordKind::Text);
		TestEqual(TEXT("Text order is preserved across compaction"), Record.Text, Expected);
	}

	FNavigationDebugRecord TrailingPolygon;
	TestTrue(TEXT("The newly enqueued polygon follows the retained text records"), Queue.Dequeue(TrailingPolygon));
	TestEqual(TEXT("Trailing record is the newly enqueued polygon"), TrailingPolygon.Kind, ENavigationDebugRecordKind::Polygon);
	TestEqual(TEXT("FIFO is empty after dispatch"), Queue.Num(), 0);
	TestEqual(TEXT("Byte-limit negative control remains accounted"),
		Queue.GetDroppedRecords(nullptr), uint64(1));
	Queue.DiscardPolygons();
	TestTrue(TEXT("Empty disable releases queue capacity"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Queue) == 0);

	return !HasAnyErrors();
}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRealGateTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.RealChannelAndNextPollTeardown",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRealGateTest::RunTest(const FString& Parameters)
{
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || GetNavigationDebugObserver())
	{
		AddInfo(TEXT("An existing navigation sink owns the global gates; isolated integration coverage is skipped."));

		return true;
	}

	const UWorld::InitializationValues Values = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
	if (!TestNotNull(TEXT("The integration world requires no project navigation configuration"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	UNavigationSystemV1* const NavigationSystem = NewObject<UNavigationSystemV1>(World);
	World->SetNavigationSystem(NavigationSystem);
	ARecastNavMesh* const NavMesh = World->SpawnActor<ARecastNavMesh>();
	if (!TestNotNull(TEXT("The integration fixture has an isolated navmesh"), NavMesh))
	{
		return false;
	}

	NavigationSystem->NavDataSet.AddUnique(NavMesh);
	ON_SCOPE_EXIT
	{
		NavigationSystem->UnregisterNavData(NavMesh);
		NavMesh->CleanUp();
	};
	FNavigationPolygonRecordingControl Control;
	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	const bool bWasCollectionActive = IsNavigationInsightsActive();
	const bool bWasCollectionRequested = IsNavigationInsightsCollectionRequested();
	const bool bWasTileTraceEnabled = IsNavigationTileDebugEnabled();
	INavigationDebugObserver* const PreviousObserver = GetNavigationDebugObserver();
	const bool bWasEventsTraceEnabled = IsNavigationEventsChannelEnabled();
	bool bStateRestored = false;
	const auto RestoreFixtureState = [this, &Control, CollectionVariable, PreviousCollectionValue, &bStateRestored,
		bWasCollectionActive, bWasCollectionRequested, bWasTileTraceEnabled, bWasEventsTraceEnabled, PreviousObserver]()
	{
		if (bStateRestored)
		{
			return;
		}
		bStateRestored = true;
		Control.Shutdown();
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bWasTileTraceEnabled);
		ToggleNavigationEventsChannel(bWasEventsTraceEnabled);
		PollNavigationInsightsGates();
		TestEqual(TEXT("Cleanup restores the NavigationEvents channel"),
			IsNavigationEventsChannelEnabled(), bWasEventsTraceEnabled);
		TestEqual(TEXT("Cleanup restores the NavigationTiles channel"),
			IsNavigationTileDebugEnabled(), bWasTileTraceEnabled);
		TestEqual(TEXT("Cleanup restores collection demand after releasing the viewer"),
			IsNavigationInsightsCollectionRequested(), bWasCollectionRequested);
		TestEqual(TEXT("Cleanup restores collection activity"), IsNavigationInsightsActive(), bWasCollectionActive);
		TestTrue(TEXT("Cleanup restores the published observer"), GetNavigationDebugObserver() == PreviousObserver);
	};
	ON_SCOPE_EXIT
	{
		RestoreFixtureState();
	};
	FNavigationPolygonRecordingRequestMessage Request;
	Request.RequestId = FGuid::NewGuid();
	Request.SessionId = FApp::GetSessionId();
	Request.InstanceId = FApp::GetInstanceId();
	Request.bSetEnabled = false;
	Request.RuntimeId = Control.HandleRequest(Request, 0).Status.RuntimeId;
	Request.bSetEnabled = true;
	Request.ControlClientId = FGuid::NewGuid();
	Request.MutationSequence = 1;
	Request.bEnabled = true;
	const FPolygonRecordingPublication Armed = Control.HandleRequest(Request, 0);
	if (!TestTrue(TEXT("The real registered channel is available"), Armed.Status.bChannelAvailable))
	{
		return false;
	}

	TestEqual(TEXT("Real channel arming awaits recording"), Armed.Status.Reason,
		ENavigationPolygonRecordingReason::AwaitingRecording);
	Control.Clear();
	PollNavigationInsightsGates();
	TestFalse(TEXT("A failed start never enables the producer"), IsNavigationTileDebugEnabled());
	TestEqual(TEXT("Arming and failed start allocate no recorder state"),
		GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	Control.RecordingStarted();
	TestTrue(TEXT("Synchronous start enables the genuine producer gate"), IsNavigationTileDebugEnabled());
	TestEqual(TEXT("The start hook itself allocates no navigation state"),
		GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	FWorldDelegates::OnWorldTickEnd.Broadcast(NavigationSystem->GetWorld(), LEVELTICK_All, 0.1f);
	const FNavigationInsightsTestStorage Recording = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("The real begin-frame gate creates recording after start"), Recording.Recording > 0);
	TestTrue(TEXT("A navigation tick creates recorder history as a positive control"), Recording.RecorderHistory > 0);
	Request.RequestId = FGuid::NewGuid();
	Request.bEnabled = false;
	++Request.MutationSequence;
	const FPolygonRecordingPublication Disabled = Control.HandleRequest(Request, 0);
	TestEqual(TEXT("Real readback confirms active disable"), Disabled.Status.Result,
		ENavigationPolygonRecordingResult::Accepted);
	TestFalse(TEXT("Active disable synchronously gates polygon production"), IsNavigationTileDebugEnabled());
	TestTrue(TEXT("Controller leaves storage disposal to the existing frame gate"),
		GetNavigationInsightsTestStorage().Recording > 0);
	PollNavigationInsightsGates();
	const FNavigationInsightsTestStorage CollectionOnly = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("The collection console variable independently preserves collection"), IsNavigationInsightsActive());
	TestEqual(TEXT("Next poll frees recording without a navigation tick"), CollectionOnly.Recording, uint64(0));
	TestEqual(TEXT("Next poll frees copied recorder history"), CollectionOnly.RecorderHistory, uint64(0));
	TestEqual(TEXT("Next poll frees the backlog"), CollectionOnly.Backlog, uint64(0));
	TestFalse(TEXT("Next poll destroys prior recording owner"), Recording.RecordingLifetime.IsValid());

	ToggleNavigationEventsChannel(true);
	TestTrue(TEXT("The state row channel independently enables"), IsNavigationEventsChannelEnabled());
	Request.bEnabled = true;
	++Request.MutationSequence;
	Control.HandleRequest(Request, 0);
	PollNavigationInsightsGates();
	FWorldDelegates::OnWorldTickEnd.Broadcast(NavigationSystem->GetWorld(), LEVELTICK_All, 0.1f);
	const FNavigationInsightsTestStorage BothSinks = GetNavigationInsightsTestStorage();
	const FString RetainedText(TEXT("Frame: recording_control_rows_retained=1"));
	QueueNavMeshDirtyDebugText(*NavMesh, RetainedText);
	TestTrue(TEXT("Row text is queued before polygon disable as a positive control"),
		FNavigationRecordingTestAccess::GetQueuedTexts().Contains(RetainedText));
	Request.bEnabled = false;
	++Request.MutationSequence;
	Control.HandleRequest(Request, 0);
	PollNavigationInsightsGates();
	TestTrue(TEXT("Disabling polygons preserves the independent state row sink"), IsNavigationEventsChannelEnabled());
	TestTrue(TEXT("State rows retain their recording allocation"), GetNavigationInsightsTestStorage().Recording > 0);
	TestTrue(TEXT("State rows retain the same recording owner"), BothSinks.RecordingLifetime.IsValid());
	TestTrue(TEXT("Next-poll polygon teardown preserves queued row text"),
		FNavigationRecordingTestAccess::GetQueuedTexts().Contains(RetainedText));
	TestTrue(TEXT("Polygon payloads cannot dispatch after disable"),
		FNavigationTileRemovalTestAccess::DrainQueuedPolygons().IsEmpty());
	ToggleNavigationEventsChannel(false);
	PollNavigationInsightsGates();
	TestEqual(TEXT("Stopping the remaining recording sink frees recording on the next poll"),
		GetNavigationInsightsTestStorage().Recording, uint64(0));

	CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
	PollNavigationInsightsGates();
	TestFalse(TEXT("Stopping every sink unpublishes the observer"), GetNavigationDebugObserver() != nullptr);
	TestEqual(TEXT("Stopping every sink releases all owned storage"),
		GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	RestoreFixtureState();

	return !HasAnyErrors();
}

#endif

#if WITH_NAVIGATION_INSIGHTS_REWIND
	using namespace UE::TraceBasedDebuggers;

	struct FTransportRuntime
	{
		FGuid RuntimeId = FGuid::NewGuid();
		FPolygonRecordingIdentity Identity{FGuid::NewGuid(), FGuid::NewGuid()};
		FPolygonRecordingChannel Channel{true, false};

		FPolygonRecordingOperations MakeOperations()
		{
			FPolygonRecordingOperations Operations;
			Operations.RuntimeId = RuntimeId;
			Operations.GetIdentity = [this]()
			{
				return Identity;
			};
			Operations.ReadChannel = [this]()
			{
				return Channel;
			};
			Operations.ToggleChannel = [this](bool bEnabled)
			{
				Channel.bEnabled = bEnabled;
			};
			Operations.bRecordingSupported = true;
			Operations.CloseViewerWindows = CloseNavigationViewerWindows;
			Operations.ClearEditorViewpoints = ClearNavigationEditorViewpoints;

			return Operations;
		}
	};

	/** Uses the same supplied-manager extension calls as Rewind without loading its implementation module. */
	class FPolygonTransportHandler : public IRemoteSessionsHandler
	{
	public:
		explicit FPolygonTransportHandler(
			const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>& Control)
			: Extension(Control)
		{
		}

		virtual void OnCreatingMessageEndpoint(
			const TSharedPtr<FRemoteSessionsManager>& Manager, FMessageEndpointBuilder& Builder) override
		{
			Extension.RegisterMessageHandlers(Manager, Builder);
		}

		virtual void OnSubscribingMessageTypes(
			const TSharedPtr<FRemoteSessionsManager>& Manager, FMessageEndpoint& Endpoint) override
		{
			Extension.RegisterMessageTypes(Manager, Endpoint);
		}

		virtual void OnBuildingFullSessionInfoResponseMessage(FFullSessionInfoResponseMessage&) override
		{
		}

		virtual void OnHandlingFullSessionInfoResponseMessage(
			const FFullSessionInfoResponseMessage&, const TSharedPtr<FSessionInfo>&) override
		{
		}

		FNavigationPolygonRecordingExtension Extension;
	};

	struct FPolygonTransportReplies
	{
		TArray<FNavigationPolygonRecordingStatusMessage> Statuses;
	};

	class FPolygonTransportCommand : public IAutomationLatentCommand
	{
	public:
		FPolygonTransportCommand(FAutomationTestBase& InTest, bool bInDefaultBus)
			: Test(InTest)
			, bDefaultBus(bInDefaultBus)
			, FirstControl(MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(First.MakeOperations()))
			, SecondControl(MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Second.MakeOperations()))
			, Replies(MakeShared<FPolygonTransportReplies, ESPMode::ThreadSafe>())
		{
		}

		virtual ~FPolygonTransportCommand() override
		{
			FirstControl->Shutdown();
			SecondControl->Shutdown();
			if (FirstManager && FirstHandler)
			{
				FirstManager->UnregisterExternalHandler(FirstHandler.ToSharedRef());
			}

			if (SecondManager && SecondHandler)
			{
				SecondManager->UnregisterExternalHandler(SecondHandler.ToSharedRef());
			}

			// The extension start hook toggles real navigation trace channels.
			ToggleNavigationEventsChannel(bWasEventsChannelEnabled);
			ToggleNavigationPathfindingChannel(bWasPathfindingChannelEnabled);
			ClearNavigationEditorViewpoints();
		}

		virtual bool Update() override
		{
			if (Stage == 0)
			{
				Bus = bDefaultBus ? IMessagingModule::Get().GetDefaultBus() :
					IMessagingModule::Get().CreateBus(TEXT("NavigationPolygonRecordingControlTest"));
				if (!Bus)
				{
					if (bDefaultBus)
					{
						Test.AddInfo(TEXT("This target has no default bus; the external-bus case covers its supported route."));
					}
					else
					{
						Test.AddError(TEXT("The isolated supplied message bus could not be created."));
					}

					return true;
				}

				FirstManager = MakeShared<FRemoteSessionsManager>();
				SecondManager = MakeShared<FRemoteSessionsManager>();
				FirstHandler = MakeShared<FPolygonTransportHandler>(FirstControl);
				SecondHandler = MakeShared<FPolygonTransportHandler>(SecondControl);
				FirstManager->RegisterExternalHandler(FirstHandler.ToSharedRef());
				SecondManager->RegisterExternalHandler(SecondHandler.ToSharedRef());
				FirstManager->ReInitializeMessagingSystem(Bus);
				SecondManager->ReInitializeMessagingSystem(Bus);
				CheckRegistration(FirstManager.ToSharedRef());
				CheckRegistration(SecondManager.ToSharedRef());
				Receiver = FMessageEndpoint::Builder("NavigationPolygonStatusTest", Bus.ToSharedRef())
					.WithInbox()
					.Handling<FNavigationPolygonRecordingStatusMessage>(
						[WeakReplies = Replies.ToWeakPtr()](
							const FNavigationPolygonRecordingStatusMessage& Status, const TSharedRef<IMessageContext>&)
						{
							const TSharedPtr<FPolygonTransportReplies, ESPMode::ThreadSafe> Pinned = WeakReplies.Pin();
							if (Pinned)
							{
								Pinned->Statuses.Add(Status);
							}
						});
				if (!Test.TestTrue(TEXT("Status receiver uses the supplied bus"), Receiver.IsValid()))
				{
					return true;
				}

				Receiver->Subscribe<FNavigationPolygonRecordingStatusMessage>();
				SendRequest(true);
				Stage = 1;

				return false;
			}

			Receiver->ProcessInbox();
			if (Stage == 4)
			{
				const TArray<TPair<uint64, FVector>> Viewpoints = GetNavigationEditorViewpoints(FPlatformTime::Seconds());
				if (Viewpoints.IsEmpty())
				{
					if (FPlatformTime::Seconds() > Deadline)
					{
						Test.AddError(TEXT("The viewpoint was not kept through the supplied bus before the bounded deadline."));

						return true;
					}

					return false;
				}

				Test.TestEqual(TEXT("Only the recording runtime keeps the bus viewpoint"), Viewpoints.Num(), 1);
				Test.TestEqual(TEXT("The bus viewpoint keeps its editor viewer ID"), Viewpoints[0].Key,
					GetNavigationEditorViewerId(Viewpoint.EditorInstanceId));
				Test.TestEqual(TEXT("The bus viewpoint keeps its location"), Viewpoints[0].Value, Viewpoint.Location);
				FirstManager->ReInitializeMessagingSystem(Bus);
				Test.TestFalse(TEXT("Endpoint rebuild synchronously disables controlled channel"), First.Channel.bEnabled);
				Test.TestTrue(TEXT("Endpoint rebuild drops kept viewpoints"),
					GetNavigationEditorViewpoints(FPlatformTime::Seconds()).IsEmpty());
				CheckRegistration(FirstManager.ToSharedRef());
				SendRequest(false);
				Stage = 2;

				return false;
			}

			const FNavigationPolygonRecordingStatusMessage* FirstReply = nullptr;
			const FNavigationPolygonRecordingStatusMessage* SecondReply = nullptr;
			for (const FNavigationPolygonRecordingStatusMessage& Status : Replies->Statuses)
			{
				if (Status.RequestId == Request.RequestId)
				{
					if (Status.InstanceId == First.Identity.InstanceId)
					{
						FirstReply = &Status;
					}
					else if (Status.InstanceId == Second.Identity.InstanceId)
					{
						SecondReply = &Status;
					}
				}
			}

			if (!FirstReply || !SecondReply)
			{
				if (FPlatformTime::Seconds() > Deadline)
				{
					Test.AddError(TEXT("Both runtime responses were not received through the supplied bus before the bounded deadline."));

					return true;
				}

				return false;
			}

			Test.TestEqual(TEXT("Unrelated runtime rejects concrete target"), SecondReply->Reason,
				ENavigationPolygonRecordingReason::IdentityMismatch);
			Test.TestFalse(TEXT("Unrelated runtime retains no preference"), SecondReply->bDesiredEnabled);
			if (Stage == 1)
			{
				Test.TestEqual(TEXT("Matching bus mutation is accepted while idle"), FirstReply->Reason,
					ENavigationPolygonRecordingReason::AwaitingRecording);
				Test.TestTrue(TEXT("Matching runtime alone arms the requested preference"), FirstReply->bDesiredEnabled);
				Test.TestFalse(TEXT("Bus mutation while idle cannot enable the producer"), First.Channel.bEnabled);
				FirstHandler->Extension.Clear();
				FirstHandler->Extension.RecordingStarted();
				Test.TestTrue(TEXT("Actual extension hook applies matching runtime preference"), First.Channel.bEnabled);
				Test.TestFalse(TEXT("Other runtime channel remains disabled"), Second.Channel.bEnabled);
				PriorRevision = FirstReply->StateRevision;
				ClearNavigationEditorViewpoints();
				Viewpoint.SessionId = First.Identity.SessionId;
				Viewpoint.InstanceId = First.Identity.InstanceId;
				Viewpoint.RuntimeId = First.RuntimeId;
				Viewpoint.EditorInstanceId = FGuid::NewGuid();
				Viewpoint.Location = FVector(1234.5, -678.25, 90.);
				Viewpoint.LifetimeSeconds = 60.f;
				FirstManager->PublishMessage(Viewpoint);
				Deadline = FPlatformTime::Seconds() + 10.;
				Stage = 4;

				return false;
			}

			if (Stage == 2)
			{
				Test.TestEqual(TEXT("Rebuilt endpoint still subscribes to status requests"), FirstReply->Result,
					ENavigationPolygonRecordingResult::Accepted);
				Test.TestFalse(TEXT("Rebuilt endpoint drops preference and correlation"), FirstReply->bDesiredEnabled);
				Test.TestTrue(TEXT("Revision stays monotonic across supplied endpoint rebuild"),
					FirstReply->StateRevision > PriorRevision);
				const FPolygonRecordingPublication ResetStatus = FirstControl->RecordingStopped();
				Test.TestFalse(TEXT("Pathfinds cannot recreate mutation correlation after rebuild"), ResetStatus.Status.RequestId.IsValid());
				Stage = 3;
			}
			else
			{
				Test.TestEqual(TEXT("Aggregate wrapper cannot mutate any concrete runtime"), FirstReply->Reason,
					ENavigationPolygonRecordingReason::IdentityMismatch);
				Test.TestFalse(TEXT("Aggregate rejection retains no desired preference"), FirstReply->bDesiredEnabled);
				++WrapperIndex;
			}

			const FGuid WrapperIds[] = {
				FRemoteSessionsManager::AllRemoteSessionsWrapperGUID,
				FRemoteSessionsManager::AllRemoteServersWrapperGUID,
				FRemoteSessionsManager::AllRemoteClientsWrapperGUID,
				FRemoteSessionsManager::AllSessionsWrapperGUID,
				FRemoteSessionsManager::CustomSessionsWrapperGUID};
			if (WrapperIndex < UE_ARRAY_COUNT(WrapperIds))
			{
				Request.RequestId = FGuid::NewGuid();
				Request.InstanceId = WrapperIds[WrapperIndex];
				Request.bSetEnabled = true;
				FirstManager->PublishMessage(Request);
				Deadline = FPlatformTime::Seconds() + 10.;

				return false;
			}

			return true;
		}

	private:
		void CheckRegistration(const TSharedRef<FRemoteSessionsManager>& Manager)
		{
			bool bRequestRegistered = false;
			bool bStatusRegistered = false;
			bool bViewpointRegistered = false;
			Manager->EnumerateMessageTypes(
				[&bRequestRegistered, &bStatusRegistered, &bViewpointRegistered](const UScriptStruct* Type)
				{
					bRequestRegistered |= Type == FNavigationPolygonRecordingRequestMessage::StaticStruct();
					bStatusRegistered |= Type == FNavigationPolygonRecordingStatusMessage::StaticStruct();
					bViewpointRegistered |= Type == FNavigationPolygonRecordingViewpointMessage::StaticStruct();
				});
			Test.TestTrue(TEXT("Request is externally registered for the supplied bridge"), bRequestRegistered);
			Test.TestTrue(TEXT("Status is externally registered for the supplied bridge"), bStatusRegistered);
			Test.TestTrue(TEXT("Viewpoint is externally registered for the supplied bridge"), bViewpointRegistered);
			Test.TestTrue(TEXT("Manager retains the supplied bus"), Manager->GetMessageBusInstance().Pin() == Bus);
		}

		void SendRequest(bool bMutation)
		{
			Request.RequestId = FGuid::NewGuid();
			Request.SessionId = First.Identity.SessionId;
			Request.InstanceId = First.Identity.InstanceId;
			Request.RuntimeId = First.RuntimeId;
			Request.bSetEnabled = bMutation;
			Request.bEnabled = true;
			if (!Request.ControlClientId.IsValid())
			{
				Request.ControlClientId = FGuid::NewGuid();
			}
			Request.MutationSequence += bMutation ? 1 : 0;
			FirstManager->PublishMessage(Request);
			Deadline = FPlatformTime::Seconds() + 10.;
		}

		FAutomationTestBase& Test;
		bool bDefaultBus;
		bool bWasEventsChannelEnabled = IsNavigationEventsChannelEnabled();
		bool bWasPathfindingChannelEnabled = IsNavigationPathfindingEnabled();
		FTransportRuntime First;
		FTransportRuntime Second;
		TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> FirstControl;
		TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> SecondControl;
		TSharedRef<FPolygonTransportReplies, ESPMode::ThreadSafe> Replies;
		TSharedPtr<IMessageBus> Bus;
		TSharedPtr<FRemoteSessionsManager> FirstManager;
		TSharedPtr<FRemoteSessionsManager> SecondManager;
		TSharedPtr<FPolygonTransportHandler> FirstHandler;
		TSharedPtr<FPolygonTransportHandler> SecondHandler;
		TSharedPtr<FMessageEndpoint> Receiver;
		FNavigationPolygonRecordingRequestMessage Request;
		FNavigationPolygonRecordingViewpointMessage Viewpoint;
		uint64 PriorRevision = 0;
		double Deadline = 0.;
		int32 Stage = 0;
		int32 WrapperIndex = 0;
	};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonExternalBusTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.ExternalBusIdentityIsolationAndRebuild",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonExternalBusTest::RunTest(const FString& Parameters)
{
	if (UE::Navigation::IsNavigationInsightsActive() || UE::Navigation::IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns the viewpoints; the isolated transport test is skipped."));

		return true;
	}

	ADD_LATENT_AUTOMATION_COMMAND(UE::Navigation::Private::FPolygonTransportCommand(*this, false));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonDefaultBusTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.DefaultBusRegistrationAndRebuild",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonDefaultBusTest::RunTest(const FString& Parameters)
{
	if (UE::Navigation::IsNavigationInsightsActive() || UE::Navigation::IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns the viewpoints; the isolated transport test is skipped."));

		return true;
	}

	ADD_LATENT_AUTOMATION_COMMAND(UE::Navigation::Private::FPolygonTransportCommand(*this, true));

	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonDefaultByCVarTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.RecordPolygonsByDefault",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonDefaultByCVarTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const DefaultVar = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Recording.RecordPolygonsByDefault"));
	if (!TestNotNull(TEXT("RecordPolygonsByDefault CVar exists"), DefaultVar))
	{
		return false;
	}

	const int32 PreviousDefault = DefaultVar->GetInt();
	ON_SCOPE_EXIT
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(PreviousDefault);
	};

	if ((DefaultVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("RecordPolygonsByDefault defaults to 1"), PreviousDefault, 1);
	}

	// CVar = 1: recording starts with polygons enabled without an explicit UI request.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		FNavigationPolygonRecordingRequestMessage IdleQuery = Fixture.Request(false);
		IdleQuery.bSetEnabled = false;
		const FPolygonRecordingPublication Idle = Control.HandleLocalRequest(IdleQuery);
		TestTrue(TEXT("With default 1, an idle status reports that the next recording records polygons"), Idle.Status.bRecordPolygonsByDefault);
		TestFalse(TEXT("With default 1, an idle status keeps the stored preference unset"), Idle.Status.bDesiredEnabled);
		TestFalse(TEXT("An idle status query does not enable the channel"), Fixture.Channel.bEnabled);

		const FPolygonRecordingPublication Started = Control.RecordingStarted();
		TestTrue(TEXT("With default 1, RecordingStarted enables the polygon channel"), Fixture.Channel.bEnabled);
		TestTrue(TEXT("With default 1, status reports channel enabled"), Started.Status.bChannelEnabled);
		TestTrue(TEXT("With default 1, status reports desired enabled"), Started.Status.bDesiredEnabled);

		// UI override turns polygons off for the session.
		FNavigationPolygonRecordingRequestMessage Disable = Fixture.Request(false);
		const FPolygonRecordingPublication Overridden = Control.HandleLocalRequest(Disable);
		TestFalse(TEXT("UI disable overrides the default for the session"), Fixture.Channel.bEnabled);
		TestFalse(TEXT("UI disable reports channel disabled"), Overridden.Status.bChannelEnabled);
		TestFalse(TEXT("UI disable reports desired disabled"), Overridden.Status.bDesiredEnabled);
		TestFalse(TEXT("UI disable clears default-armed status"), Overridden.Status.bRecordPolygonsByDefault);

		// Restarting the session keeps the explicit UI override.
		const FPolygonRecordingPublication StoppedAfterOverride = Control.RecordingStopped();
		TestFalse(TEXT("Idle status after explicit UI disable does not report default armed"),
			StoppedAfterOverride.Status.bRecordPolygonsByDefault);
		Control.RecordingStarted();
		TestFalse(TEXT("Explicit UI disable persists across restart"), Fixture.Channel.bEnabled);
		Control.Shutdown();
	}

	// CVar = 0: recording starts with polygons disabled; UI can still enable them.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(0);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		FNavigationPolygonRecordingRequestMessage IdleQuery = Fixture.Request(false);
		IdleQuery.bSetEnabled = false;
		TestFalse(TEXT("With default 0, an idle status reports that the next recording skips polygons"),
			Control.HandleLocalRequest(IdleQuery).Status.bRecordPolygonsByDefault);
		const FPolygonRecordingPublication Started = Control.RecordingStarted();
		TestFalse(TEXT("With default 0, RecordingStarted leaves polygons disabled"), Fixture.Channel.bEnabled);
		TestFalse(TEXT("With default 0, status reports channel disabled"), Started.Status.bChannelEnabled);
		TestFalse(TEXT("With default 0, status reports desired disabled"), Started.Status.bDesiredEnabled);

		// UI override turns polygons on for the session.
		FNavigationPolygonRecordingRequestMessage Enable = Fixture.Request(true);
		const FPolygonRecordingPublication Overridden = Control.HandleLocalRequest(Enable);
		TestTrue(TEXT("UI enable overrides default 0"), Fixture.Channel.bEnabled);
		TestTrue(TEXT("UI enable reports channel enabled"), Overridden.Status.bChannelEnabled);
		Control.Shutdown();
	}

	// CVar = 1 with no mutation: ReplaceEndpoint keeps default polygon recording active while started.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		Control.RecordingStarted();
		TestTrue(TEXT("Default 1 enabled channel before ReplaceEndpoint"), Fixture.Channel.bEnabled);
		Control.ReplaceEndpoint();
		TestTrue(TEXT("ReplaceEndpoint keeps default polygon recording active during a started recording"),
			Fixture.Channel.bEnabled);
		Control.RecordingStopped();
		TestFalse(TEXT("Stop disables the channel after ReplaceEndpoint"), Fixture.Channel.bEnabled);
		Control.Shutdown();
	}

	// CVar = 1 -> 0 during RecordingStarted retry disables the default-enabled channel.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		Control.RecordingStarted();
		TestTrue(TEXT("First RecordingStarted enables default channel"), Fixture.Channel.bEnabled);
		DefaultVar->ReplaceCurrentPriorityAndTag(0);
		Control.RecordingStarted();
		TestFalse(TEXT("Retry with CVar=0 disables the previously default-enabled channel"), Fixture.Channel.bEnabled);
		Control.Shutdown();
	}

	// CVar = 1 with no mutation: limits-only sync updates limits without locking in an explicit enable preference (BugHawk 970983).
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FPolygonRecordingOperations Operations = Fixture.MakeOperations();
		Operations.ApplyRecordingLimits = SetNavigationTileRecordingLimits;
		Operations.ClearRecordingLimits = ClearNavigationTileRecordingLimits;
		FNavigationPolygonRecordingControl Control(MoveTemp(Operations));
		ON_SCOPE_EXIT
		{
			Control.Shutdown();
		};
		Control.RecordingStarted();
		TestTrue(TEXT("Default 1 enabled channel before limits-only sync"), Fixture.Channel.bEnabled);

		FNavigationPolygonRecordingRequestMessage LimitsOnly = Fixture.Request(true);
		LimitsOnly.bSetEnabled = false;
		LimitsOnly.bSetRecordingLimits = true;
		LimitsOnly.PolygonWindowTiles = 7;
		LimitsOnly.PolygonBytesPerSecond = 524288;
		const FPolygonRecordingPublication Synced = Control.HandleLocalRequest(LimitsOnly);
		TestEqual(TEXT("Limits-only sync applies window tiles"), Synced.Status.PolygonWindowTiles, 7);
		TestEqual(TEXT("Limits-only sync applies bytes per second"), Synced.Status.PolygonBytesPerSecond, 524288);

		Control.RecordingStopped();
		DefaultVar->ReplaceCurrentPriorityAndTag(0);
		Control.RecordingStarted();
		TestFalse(TEXT("Turning off default after limits-only sync disables polygons on next recording"), Fixture.Channel.bEnabled);
	}

	// CVar = 0 with an independently enabled channel: limits-only request applies limits without disabling the channel, closing windows or clearing viewpoints.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(0);
		FPolygonControlFixture Fixture;
		int32 CloseWindowsCalls = 0;
		int32 ClearViewpointsCalls = 0;
		FPolygonRecordingOperations Operations = Fixture.MakeOperations();
		Operations.ApplyRecordingLimits = SetNavigationTileRecordingLimits;
		Operations.ClearRecordingLimits = ClearNavigationTileRecordingLimits;
		Operations.CloseViewerWindows = [&CloseWindowsCalls]()
		{
			++CloseWindowsCalls;
		};
		Operations.ClearEditorViewpoints = [&ClearViewpointsCalls]()
		{
			++ClearViewpointsCalls;
		};
		FNavigationPolygonRecordingControl Control(MoveTemp(Operations));
		ON_SCOPE_EXIT
		{
			Control.Shutdown();
		};
		Fixture.Channel.bEnabled = true;
		Control.RecordingStarted();
		const int32 TogglesBefore = Fixture.ToggleCount;
		const int32 CloseBefore = CloseWindowsCalls;
		const int32 ClearBefore = ClearViewpointsCalls;

		FNavigationPolygonRecordingRequestMessage LimitsOnly = Fixture.Request(false);
		LimitsOnly.bSetEnabled = false;
		LimitsOnly.bSetRecordingLimits = true;
		LimitsOnly.PolygonWindowTiles = 9;
		LimitsOnly.PolygonBytesPerSecond = 131072;
		const FPolygonRecordingPublication Synced = Control.HandleLocalRequest(LimitsOnly);
		TestEqual(TEXT("Limits-only request on independently enabled channel is accepted"),
			Synced.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestTrue(TEXT("Limits-only request keeps independently enabled channel on"), Fixture.Channel.bEnabled);
		TestEqual(TEXT("Limits-only request does not toggle the channel"), Fixture.ToggleCount, TogglesBefore);
		TestEqual(TEXT("Limits-only request does not close viewer windows"), CloseWindowsCalls, CloseBefore);
		TestEqual(TEXT("Limits-only request does not clear editor viewpoints"), ClearViewpointsCalls, ClearBefore);
		TestEqual(TEXT("Limits-only request applies window tiles to the active channel"), Synced.Status.PolygonWindowTiles, 9);
		TestEqual(TEXT("Limits-only request applies bytes per second to the active channel"), Synced.Status.PolygonBytesPerSecond, 131072);
		Control.RecordingStopped();
		TestTrue(TEXT("Stopping after a limits-only request keeps an independently enabled channel untouched"), Fixture.Channel.bEnabled);
		int32 RestoredWindow = 0;
		int32 RestoredBytes = 0;
		GetNavigationTileRecordingLimits(RestoredWindow, RestoredBytes);
		TestNotEqual(TEXT("Stopping after a limits-only request clears the custom window limit"), RestoredWindow, 9);

		// Restarting while the channel is still independently enabled reapplies the retained limits.
		const FPolygonRecordingPublication Restarted = Control.RecordingStarted();
		TestEqual(TEXT("Restarting with an independently enabled channel reapplies custom window limit"),
			Restarted.Status.PolygonWindowTiles, 9);
		TestEqual(TEXT("Restarting with an independently enabled channel reapplies custom bytes limit"),
			Restarted.Status.PolygonBytesPerSecond, 131072);

		// An unrelated explicit disable preference does not roll back a later limits-only request on an independently enabled channel.
		FNavigationPolygonRecordingRequestMessage ExplicitDisable = Fixture.Request(false);
		ExplicitDisable.bSetEnabled = true;
		Control.HandleLocalRequest(ExplicitDisable);
		Fixture.Channel.bEnabled = true;
		FNavigationPolygonRecordingRequestMessage SecondLimitsOnly = Fixture.Request(false);
		SecondLimitsOnly.bSetEnabled = false;
		SecondLimitsOnly.bSetRecordingLimits = true;
		SecondLimitsOnly.PolygonWindowTiles = 11;
		SecondLimitsOnly.PolygonBytesPerSecond = 262144;
		const FPolygonRecordingPublication SecondSynced = Control.HandleLocalRequest(SecondLimitsOnly);
		TestEqual(TEXT("Limits-only request succeeds despite unrelated disable preference mismatch"),
			SecondSynced.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("Limits-only request with mismatch does not report ApplyFailed"),
			SecondSynced.Status.Reason, ENavigationPolygonRecordingReason::None);
		TestEqual(TEXT("Limits-only request applies new window limit despite mismatch"),
			SecondSynced.Status.PolygonWindowTiles, 11);
		TestTrue(TEXT("Limits-only request still keeps the independently enabled channel on"), Fixture.Channel.bEnabled);

		// Retrying the same accepted limits-only request keeps reporting Accepted, not ApplyFailed.
		const FPolygonRecordingPublication RetriedSynced = Control.HandleLocalRequest(SecondLimitsOnly);
		TestEqual(TEXT("Retried limits-only request remains Accepted"),
			RetriedSynced.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("Retried limits-only request does not report ApplyFailed"),
			RetriedSynced.Status.Reason, ENavigationPolygonRecordingReason::None);

		const int32 TogglesBeforeStartRetry = Fixture.ToggleCount;
		TestFalse(TEXT("Startup retry does not publish a result for the older disable"),
			Control.RecordingStarted(EPolygonRecordingStart::Retry).bValid);
		TestEqual(TEXT("Startup retry does not toggle the channel"), Fixture.ToggleCount, TogglesBeforeStartRetry);
		TestTrue(TEXT("Startup retry keeps the independently enabled channel on"), Fixture.Channel.bEnabled);
		int32 RetryWindow = 0;
		int32 RetryBytes = 0;
		GetNavigationTileRecordingLimits(RetryWindow, RetryBytes);
		TestEqual(TEXT("Startup retry preserves the accepted window limit"), RetryWindow, 11);
		TestEqual(TEXT("Startup retry preserves the accepted byte limit"), RetryBytes, 262144);

		// A failed explicit disable preserves the previously applied limits on the still-enabled channel.
		Fixture.bApply = false;
		FNavigationPolygonRecordingRequestMessage FailedDisable = Fixture.Request(false);
		FailedDisable.bSetEnabled = true;
		const FPolygonRecordingPublication Failed = Control.HandleLocalRequest(FailedDisable);
		TestEqual(TEXT("Failed explicit disable reports ApplyFailed"),
			Failed.Status.Reason, ENavigationPolygonRecordingReason::ApplyFailed);
		TestEqual(TEXT("Failed explicit disable preserves active window limit on the still-enabled channel"),
			Failed.Status.PolygonWindowTiles, 11);
		Fixture.bApply = true;
		Control.RecordingStopped(EPolygonRecordingChannelOwner::Rewind);
		TestTrue(TEXT("Rewind stop leaves the independently enabled channel on"), Fixture.Channel.bEnabled);
		Control.RecordingStarted();
		TestFalse(TEXT("The next recording still applies the explicit disable preference"), Fixture.Channel.bEnabled);
	}

	// CVar = 1 with no mutation: RecordingStopped disables the channel and clears desired.
	{
		DefaultVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		Control.RecordingStarted();
		TestTrue(TEXT("Default 1 enabled channel on start"), Fixture.Channel.bEnabled);
		const FPolygonRecordingPublication Stopped = Control.RecordingStopped();
		TestFalse(TEXT("Stop disables the channel enabled by default"), Fixture.Channel.bEnabled);
		TestFalse(TEXT("Stop clears default desired when no explicit UI mutation exists"), Stopped.Status.bDesiredEnabled);
		Control.Shutdown();
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInsightsKillSwitchTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.KillSwitch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationInsightsKillSwitchTest::RunTest(const FString& Parameters)
{
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled()
		|| IsNavigationPathfindingEnabled() || GetNavigationDebugObserver() != nullptr)
	{
		AddInfo(TEXT("Active navigation collection owns recording; the isolated kill-switch test is skipped."));
		return true;
	}

	IConsoleVariable* const EnabledVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Insights.Enabled"));
	IConsoleVariable* const DefaultPolygonsVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.RecordPolygonsByDefault"));
	if (!TestNotNull(TEXT("ai.debug.nav.Insights.Enabled CVar exists"), EnabledVar)
		|| !TestNotNull(TEXT("RecordPolygonsByDefault CVar exists"), DefaultPolygonsVar))
	{
		return false;
	}

	const int32 PreviousEnabled = EnabledVar->GetInt();
	const int32 PreviousDefaultPolygons = DefaultPolygonsVar->GetInt();
	const bool bWasEventsEnabled = IsNavigationEventsChannelEnabled();
	const bool bWasPathfindingEnabled = IsNavigationPathfindingEnabled();
	const bool bWasTilesEnabled = IsNavigationTileDebugEnabled();
	ON_SCOPE_EXIT
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(PreviousEnabled);
		DefaultPolygonsVar->ReplaceCurrentPriorityAndTag(PreviousDefaultPolygons);
		ToggleNavigationEventsChannel(bWasEventsEnabled);
		ToggleNavigationPathfindingChannel(bWasPathfindingEnabled);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bWasTilesEnabled);
		PollNavigationInsightsGates();
	};

	if ((EnabledVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("ai.debug.nav.Insights.Enabled defaults to 1"), PreviousEnabled, 1);
	}
	TestFalse(TEXT("Kill switch CVar is not read-only"), (EnabledVar->GetFlags() & ECVF_ReadOnly) != 0);
	TestFalse(TEXT("Kill switch CVar is not cheat-only"), (EnabledVar->GetFlags() & ECVF_Cheat) != 0);

	DefaultPolygonsVar->ReplaceCurrentPriorityAndTag(1);
	EnabledVar->ReplaceCurrentPriorityAndTag(1);

	// 1 -> 0 mid-collection stops collection and disables NI-owned channels.
	{
		FPolygonControlFixture Fixture;
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
			MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
		FNavigationPolygonRecordingExtension Extension(Control);
		Extension.RecordingStarted();
		PollNavigationInsightsGates();
		TestTrue(TEXT("Collection activates while enabled"), IsNavigationInsightsActive());
		TestTrue(TEXT("Polygon channel enables by default while enabled"), Fixture.Channel.bEnabled);
		TestTrue(TEXT("NavigationEvents channel enables while enabled"), IsNavigationEventsChannelEnabled());
		TestTrue(TEXT("NavigationPathfinding channel enables while enabled"), IsNavigationPathfindingEnabled());

		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		TestFalse(TEXT("1 -> 0 stops collection immediately via CVar handler"), IsNavigationInsightsActive());
		TestFalse(TEXT("1 -> 0 disables polygon channel"), Fixture.Channel.bEnabled);
		TestFalse(TEXT("1 -> 0 disables NavigationEvents channel"), IsNavigationEventsChannelEnabled());
		TestFalse(TEXT("1 -> 0 disables NavigationPathfinding channel"), IsNavigationPathfindingEnabled());

		Extension.RecordingStopped();
		Extension.Shutdown();
	}

	// RecordingStarted while 0 enables nothing and starts no collection.
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		FPolygonControlFixture Fixture;
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
			MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
		FNavigationPolygonRecordingExtension Extension(Control);
		Extension.RecordingStarted();
		PollNavigationInsightsGates();
		TestFalse(TEXT("RecordingStarted with 0 does not start collection"), IsNavigationInsightsActive());
		TestFalse(TEXT("RecordingStarted with 0 does not enable polygon channel"), Fixture.Channel.bEnabled);
		TestFalse(TEXT("RecordingStarted with 0 does not enable NavigationEvents channel"), IsNavigationEventsChannelEnabled());
		TestFalse(TEXT("RecordingStarted with 0 does not enable NavigationPathfinding channel"), IsNavigationPathfindingEnabled());

		// 0 -> 1 restores normal behavior on the next recording.
		EnabledVar->ReplaceCurrentPriorityAndTag(1);
		Extension.RecordingStarted();
		PollNavigationInsightsGates();
		TestTrue(TEXT("0 -> 1 resumes collection on next RecordingStarted"), IsNavigationInsightsActive());
		TestTrue(TEXT("0 -> 1 resumes default polygon channel"), Fixture.Channel.bEnabled);
		TestTrue(TEXT("0 -> 1 resumes NavigationEvents channel"), IsNavigationEventsChannelEnabled());
		TestTrue(TEXT("0 -> 1 resumes NavigationPathfinding channel"), IsNavigationPathfindingEnabled());

		Extension.RecordingStopped();
		Extension.Shutdown();
	}

	// Kill switch with an active explicit UI enable preference reports Accepted/None (not ApplyFailed/Rejected) (BugHawk 971796).
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(1);
		FPolygonControlFixture Fixture;
		FNavigationPolygonRecordingControl Control(Fixture.MakeOperations());
		Control.RecordingStarted();
		const FPolygonRecordingPublication Armed = Control.HandleLocalRequest(Fixture.Request(true));
		TestEqual(TEXT("UI enable is accepted while enabled"), Armed.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestTrue(TEXT("UI enable turns polygon channel on"), Fixture.Channel.bEnabled);

		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		const FPolygonRecordingPublication Killed = Control.DisableForKillSwitch();
		TestFalse(TEXT("Kill switch disables polygon channel with explicit UI preference"), Fixture.Channel.bEnabled);
		TestEqual(TEXT("Kill switch status is Accepted, not Rejected"), Killed.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("Kill switch status reason is None, not ApplyFailed"), Killed.Status.Reason, ENavigationPolygonRecordingReason::None);
		TestFalse(TEXT("Kill switch status reports channel disabled"), Killed.Status.bChannelEnabled);

		const FPolygonRecordingPublication WhileKilled = Control.HandleLocalRequest(Fixture.Request(true));
		TestEqual(TEXT("UI enable while killed does not report ApplyFailed"), WhileKilled.Status.Result, ENavigationPolygonRecordingResult::Accepted);
		TestEqual(TEXT("UI enable while killed has reason None"), WhileKilled.Status.Reason, ENavigationPolygonRecordingReason::None);
		TestFalse(TEXT("UI enable while killed leaves polygon channel off"), Fixture.Channel.bEnabled);
		Control.Shutdown();
	}

	// Channels enabled independently before RecordingStarted are restored to enabled when the kill switch triggers, while collection still stops (BugHawk 971815).
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(1);
		ToggleNavigationEventsChannel(true);
		ToggleNavigationPathfindingChannel(false);
		FPolygonControlFixture Fixture;
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
			MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
		FNavigationPolygonRecordingExtension Extension(Control);
		Extension.RecordingStarted();
		PollNavigationInsightsGates();
		TestTrue(TEXT("Collection activates with independent NavigationEvents channel"), IsNavigationInsightsActive());
		TestTrue(TEXT("Extension enables NavigationPathfinding"), IsNavigationPathfindingEnabled());

		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		TestFalse(TEXT("Kill switch stops collection even with independently enabled NavigationEvents"), IsNavigationInsightsActive());
		TestTrue(TEXT("Kill switch restores independently enabled NavigationEvents channel"), IsNavigationEventsChannelEnabled());
		TestFalse(TEXT("Kill switch turns off extension-enabled NavigationPathfinding channel"), IsNavigationPathfindingEnabled());

		Extension.RecordingStopped();
		Extension.Shutdown();
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
	}

#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	// The Rewind owner owns core Rewind channels (Object, ObjectProperties, Frame), so the kill switch turns off only navigation channels.
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(1);
		ToggleNavigationEventsChannel(false);
		ToggleNavigationPathfindingChannel(false);
		UE::Trace::FChannel* const ObjectChannel = UE::Trace::FindChannel(TEXT("Object"));
		UE::Trace::FChannel* const ObjectPropertiesChannel = UE::Trace::FindChannel(TEXT("ObjectProperties"));
		UE::Trace::FChannel* const FrameChannel = UE::Trace::FindChannel(TEXT("Frame"));
		const bool bWasObjectEnabled = ObjectChannel && ObjectChannel->IsEnabled();
		const bool bWasObjectPropertiesEnabled = ObjectPropertiesChannel && ObjectPropertiesChannel->IsEnabled();
		const bool bWasFrameEnabled = FrameChannel && FrameChannel->IsEnabled();
		ON_SCOPE_EXIT
		{
			if (ObjectChannel)
			{
				ObjectChannel->Toggle(bWasObjectEnabled);
			}
			if (ObjectPropertiesChannel)
			{
				ObjectPropertiesChannel->Toggle(bWasObjectPropertiesEnabled);
			}
			if (FrameChannel)
			{
				FrameChannel->Toggle(bWasFrameEnabled);
			}
		};
		FPolygonControlFixture Fixture;
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control =
			MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>(Fixture.MakeOperations());
		FNavigationPolygonRecordingExtension Extension(Control, EPolygonRecordingChannelOwner::Rewind);
		Extension.RecordingStarted();
		PollNavigationInsightsGates();
		TestTrue(TEXT("Rewind-owned recording activates collection"), IsNavigationInsightsActive());
		TestTrue(TEXT("Rewind-owned recording enables NavigationEvents"), IsNavigationEventsChannelEnabled());
		if (ObjectChannel)
		{
			TestTrue(TEXT("Object channel is enabled during Rewind-owned recording"), ObjectChannel->IsEnabled());
		}
		if (ObjectPropertiesChannel)
		{
			TestTrue(TEXT("ObjectProperties channel is enabled during Rewind-owned recording"), ObjectPropertiesChannel->IsEnabled());
		}
		if (FrameChannel)
		{
			TestTrue(TEXT("Frame channel is enabled during Rewind-owned recording"), FrameChannel->IsEnabled());
		}

		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		TestFalse(TEXT("Kill switch stops Rewind-owned collection"), IsNavigationInsightsActive());
		TestFalse(TEXT("Kill switch turns off Rewind-owned NavigationEvents channel"), IsNavigationEventsChannelEnabled());
		TestFalse(TEXT("Kill switch turns off Rewind-owned NavigationPathfinding channel"), IsNavigationPathfindingEnabled());
		if (ObjectChannel)
		{
			TestTrue(TEXT("Kill switch leaves Rewind's Object channel enabled"), ObjectChannel->IsEnabled());
		}
		if (ObjectPropertiesChannel)
		{
			TestTrue(TEXT("Kill switch leaves Rewind's ObjectProperties channel enabled"), ObjectPropertiesChannel->IsEnabled());
		}
		if (FrameChannel)
		{
			TestTrue(TEXT("Kill switch leaves Rewind's Frame channel enabled"), FrameChannel->IsEnabled());
		}

		Extension.RecordingStopped();
		Extension.Shutdown();
		ToggleNavigationEventsChannel(false);
		ToggleNavigationPathfindingChannel(false);
		PollNavigationInsightsGates();
	}
#endif

	// Direct NavigationTiles channel without a recording control clears editor viewpoints and stops collection on kill switch (BugHawk 971862).
	{
		EnabledVar->ReplaceCurrentPriorityAndTag(1);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
		PollNavigationInsightsGates();
		TestTrue(TEXT("Direct NavigationTiles channel activates collection"), IsNavigationInsightsActive());
		const FGuid ViewpointId = FGuid::NewGuid();
		TestTrue(TEXT("Editor viewpoint registers while enabled"), SetNavigationEditorViewpoint(ViewpointId, FVector(10., 20., 30.), 10.f, 1.0));
		TestEqual(TEXT("One editor viewpoint is active before kill switch"), GetNavigationEditorViewpoints(1.0).Num(), 1);

		EnabledVar->ReplaceCurrentPriorityAndTag(0);
		TestFalse(TEXT("Kill switch stops collection for direct NavigationTiles channel"), IsNavigationInsightsActive());
		TestEqual(TEXT("Kill switch clears editor viewpoints without a recording control"), GetNavigationEditorViewpoints(1.0).Num(), 0);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		PollNavigationInsightsGates();
	}

	return !HasAnyErrors();
}

} // namespace UE::Navigation::Private

#endif
