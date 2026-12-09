// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationControlTickerLifetimeTest,
	"System.Navigation.Insights.Editor.Idle.ControllerTickerExistsOnlyForWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationControlTickerLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	double Now = 0.;
	const TSharedRef<FRecordingTransport> RecordingTransport = MakeShared<FRecordingTransport>([&Now]()
	{
		return Now;
	});
	ON_SCOPE_EXIT
	{
		RecordingTransport->Stop();
	};
	RecordingTransport->InitializeLocal();
	RecordingTransport->Refresh();
	RecordingTransport->Observe(nullptr);
	TestFalse(TEXT("Initializing without a target registers no ticker"), RecordingTransport->TickHandle.IsValid());

	const FGuid Instance = FGuid::NewGuid();
	RecordingTransport->SelectTarget(Instance);
	TestTrue(TEXT("A pending selection status request registers the ticker"), RecordingTransport->TickHandle.IsValid());
	FNavigationPolygonRecordingStatusMessage Reply;
	Reply.InstanceId = Instance;
	Reply.SessionId = FGuid::NewGuid();
	Reply.RuntimeId = FGuid::NewGuid();
	Reply.RequestId = RecordingTransport->Client.GetStatus().RequestId;
	Reply.StateRevision = 1;
	Reply.Result = ENavigationPolygonRecordingResult::Accepted;
	Reply.bChannelAvailable = true;
	RecordingTransport->Receive(Reply, RecordingTransport->Client.GetGeneration());
	TestFalse(TEXT("An Off response retires the status request ticker"), RecordingTransport->TickHandle.IsValid());

	RecordingTransport->SetDesired(true);
	TestTrue(TEXT("A pending toggle registers the ticker"), RecordingTransport->TickHandle.IsValid());
	Reply.RequestId = RecordingTransport->Client.GetStatus().RequestId;
	Reply.StateRevision = 2;
	Reply.bDesiredEnabled = true;
	Reply.bChannelEnabled = true;
	Reply.bRecordingStarted = true;
	RecordingTransport->Receive(Reply, RecordingTransport->Client.GetGeneration());
	TestEqual(TEXT("Readback confirms On"), RecordingTransport->Client.GetStatus().State,
		ENavigationPolygonControlState::On);
	TestTrue(TEXT("On retains the ticker for camera streaming and transport checks"),
		RecordingTransport->TickHandle.IsValid());

	RecordingTransport->SetDesired(false);
	Reply.RequestId = RecordingTransport->Client.GetStatus().RequestId;
	Reply.StateRevision = 3;
	Reply.bDesiredEnabled = false;
	Reply.bChannelEnabled = false;
	RecordingTransport->Receive(Reply, RecordingTransport->Client.GetGeneration());
	TestFalse(TEXT("Turning control Off retires the ticker"), RecordingTransport->TickHandle.IsValid());

	RecordingTransport->SelectTarget(FGuid::NewGuid());
	TestTrue(TEXT("A new selection wakes retries"), RecordingTransport->TickHandle.IsValid());
	Now = 11.;
	RecordingTransport->Client.Tick();
	RecordingTransport->RefreshSchedule();
	TestEqual(TEXT("Unanswered discovery reaches its bounded timeout"), RecordingTransport->Client.GetStatus().State,
		ENavigationPolygonControlState::TimedOut);
	TestFalse(TEXT("A timeout leaves no discovery ticker"), RecordingTransport->TickHandle.IsValid());
	RecordingTransport->SelectTarget(FGuid::NewGuid());
	TestTrue(TEXT("Another explicit selection restarts discovery"), RecordingTransport->TickHandle.IsValid());
	RecordingTransport->SelectTarget(FGuid());
	TestFalse(TEXT("Clearing selection removes the ticker"), RecordingTransport->TickHandle.IsValid());
	RecordingTransport->SelectTarget(FGuid::NewGuid());
	RecordingTransport->Stop();
	TestFalse(TEXT("Shutdown removes a pending ticker"), RecordingTransport->TickHandle.IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLocalTransportIdentityTest,
	"System.Navigation.Insights.Editor.RecordingControl.LocalTransportRejectsStaleMutation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLocalTransportIdentityTest::RunTest(const FString&)
{
	FNavigationPolygonRecordingRequestMessage Query;
	Query.RequestId = FGuid::NewGuid();
	Query.InstanceId = FApp::GetInstanceId();
	Query.SessionId = FApp::GetSessionId();
	Query.bSetEnabled = false;
	const FNavigationPolygonRecordingStatusMessage Before =
		UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(Query);
	if (!TestTrue(TEXT("The local runtime accepts the current identities"),
		Before.Result == ENavigationPolygonRecordingResult::Accepted))
	{
		return false;
	}

	const TSharedRef<UE::Navigation::Rewind::FRecordingTransport> LocalTransport =
		MakeShared<UE::Navigation::Rewind::FRecordingTransport>();
	LocalTransport->bLocalTarget = true;
	// A mutation must carry the runtime identity and control epoch, so only the stale session can cause the rejection.
	FNavigationPolygonRecordingRequestMessage Restore = Query;
	Restore.RuntimeId = Before.RuntimeId;
	Restore.ControlEpoch = Before.ControlEpoch;
	Restore.bSetEnabled = true;
	Restore.bEnabled = Before.bDesiredEnabled;
	Restore.ControlClientId = FGuid::NewGuid();
	Restore.MutationSequence = 2;
	ON_SCOPE_EXIT
	{
		// Restoring only after a wrongly accepted mutation keeps a passing run from leaving a preference behind.
		if (UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(Query).bDesiredEnabled != Before.bDesiredEnabled)
		{
			UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(Restore);
		}
		LocalTransport->Stop();
	};

	LocalTransport->Client.TransportChanged(true);
	LocalTransport->Client.Select(Query.InstanceId);
	TestEqual(TEXT("A local read-only bootstrap learns the current session"),
		LocalTransport->Client.GetStatus().SessionId, Query.SessionId);
	FNavigationPolygonRecordingRequestMessage Stale = Restore;
	Stale.RequestId = FGuid::NewGuid();
	Stale.SessionId = FGuid::NewGuid();
	Stale.MutationSequence = 1;
	Stale.bEnabled = !Before.bDesiredEnabled;
	LocalTransport->Publish(Stale);
	const FNavigationPolygonRecordingStatusMessage After =
		UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(Query);
	TestEqual(TEXT("Local transport preserves stale identity so the runtime rejects the mutation"),
		After.bDesiredEnabled, Before.bDesiredEnabled);
	TestEqual(TEXT("A rejected local mutation leaves channel state unchanged"),
		After.bChannelEnabled, Before.bChannelEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorManagerRetirementTest,
	"System.Navigation.Insights.Editor.RecordingControl.UnregisterBeforeSessionExpiration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorManagerRetirementTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind;
	const TSharedRef<FRemoteSessionsManager> Manager = MakeShared<FRemoteSessionsManager>();
	const TSharedRef<FSessionInfo> Session = MakeShared<FSessionInfo>();
	Session->InstanceId = FGuid::NewGuid();
	TSharedPtr<FRecordingTransport> RecordingTransport = MakeShared<FRecordingTransport>();
	RecordingTransport->BindManager(Manager);
	RecordingTransport->Selection = Session;
	TestTrue(TEXT("Production transport subscribes to messaging readiness"),
		Manager->OnMessagingInitialized().IsBound());
	TestTrue(TEXT("Production transport subscribes to recording start"),
		Manager->OnSessionRecordingStarted().IsBound());
	TestTrue(TEXT("Production transport subscribes to recording stop"),
		Manager->OnSessionRecordingStopped().IsBound());
	TestTrue(TEXT("Production transport subscribes to session expiration"),
		Manager->OnSessionExpired().IsBound());

	RecordingTransport->Stop();
	TestFalse(TEXT("Stop unregisters messaging readiness before manager destruction"),
		Manager->OnMessagingInitialized().IsBound());
	TestFalse(TEXT("Stop unregisters recording start before manager destruction"),
		Manager->OnSessionRecordingStarted().IsBound());
	TestFalse(TEXT("Stop unregisters recording stop before manager destruction"),
		Manager->OnSessionRecordingStopped().IsBound());
	TestFalse(TEXT("Stop unregisters expiration while the selected session still exists"),
		Manager->OnSessionExpired().IsBound());
	TestFalse(TEXT("Stop releases the selected session"), RecordingTransport->Selection.IsValid());
	TestFalse(TEXT("Stop rejects new recording preferences"),
		RecordingTransport->Client.SetDesired(true));

	const TWeakPtr<FRecordingTransport> RetiredTransport = RecordingTransport;
	RecordingTransport.Reset();
	TestFalse(TEXT("Manager subscriptions do not retain the stopped transport"), RetiredTransport.IsValid());
	Manager->OnSessionExpired().Broadcast(Session);
	TestFalse(TEXT("Later session expiration cannot retain the stopped transport"), RetiredTransport.IsValid());

	return true;
}

