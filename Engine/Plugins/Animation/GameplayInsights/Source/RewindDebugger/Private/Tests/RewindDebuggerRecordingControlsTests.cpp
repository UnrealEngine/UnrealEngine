// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Logging/LogMacros.h"
#include "RemoteSessionsManager.h"
#include "RewindDebugger.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerRecordingControls.h"
#include "SessionInfo.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerRecordedByOtherTest, "System.RewindDebugger.RecordingControls.RecordedByOther",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerRecordedByOtherTest::RunTest(const FString& Parameters)
{
	using UE::RewindDebugger::FDebuggerRecordingControls;
	using UE::TraceBasedDebuggers::FRecordingStatusMessage;

	const FGuid DebuggerId = FGuid::NewGuid();
	const FGuid InstanceId = FGuid::NewGuid();

	FRecordingStatusMessage NoRecording;
	TestFalse(TEXT("A session nobody records is not recorded by another debugger"),
		FDebuggerRecordingControls::IsRecordedByOther(NoRecording, DebuggerId, InstanceId));

	FRecordingStatusMessage OwnRecording;
	OwnRecording.DebuggerId = DebuggerId;
	OwnRecording.RequesterId = InstanceId;
	TestFalse(TEXT("A recording this debugger requested from this editor is its own"),
		FDebuggerRecordingControls::IsRecordedByOther(OwnRecording, DebuggerId, InstanceId));

	FRecordingStatusMessage OtherDebugger = OwnRecording;
	OtherDebugger.DebuggerId = FGuid::NewGuid();
	TestTrue(TEXT("A recording of another debugger type belongs to another debugger"),
		FDebuggerRecordingControls::IsRecordedByOther(OtherDebugger, DebuggerId, InstanceId));

	FRecordingStatusMessage OtherEditor = OwnRecording;
	OtherEditor.RequesterId = FGuid::NewGuid();
	TestTrue(TEXT("A recording another editor instance requested belongs to another debugger"),
		FDebuggerRecordingControls::IsRecordedByOther(OtherEditor, DebuggerId, InstanceId));

	FRecordingStatusMessage NoRequester;
	NoRequester.DebuggerId = FGuid::NewGuid();
	TestFalse(TEXT("A recording state without a requester names no recording"),
		FDebuggerRecordingControls::IsRecordedByOther(NoRequester, DebuggerId, InstanceId));
	return true;
}

#if WITH_TRACE_BASED_DEBUGGERS && UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
DEFINE_LOG_CATEGORY_STATIC(LogRewindDebuggerRecordingControlsTest, Log, All);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerLocalTransportTest, "System.RewindDebugger.RecordingControls.LocalTransport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerLocalTransportTest::RunTest(const FString& Parameters)
{
	using namespace UE::RewindDebugger;
	using namespace UE::TraceBasedDebuggers;

	const TSharedPtr<FRemoteSessionsManager> Manager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	if (!TestTrue(TEXT("Recording sessions manager is available"), Manager.IsValid()))
	{
		return false;
	}

	struct AUTORTFM_ENABLE FTestSession : FSessionInfo
	{
		void AdvertiseNoTransport(const FGuid& DebuggerId)
		{
			SupportedTransportModesByDebugger.Add(DebuggerId, ETraceTransportCapabilities::None);
		}
	};

	struct AUTORTFM_ENABLE FTestControls : FDebuggerRecordingControls
	{
		using FDebuggerRecordingControls::FDebuggerRecordingControls;

		virtual TSharedPtr<FSessionInfo> GetLocalSessionInfo() const override
		{
			return LocalSession;
		}

		virtual bool IsRecordingAvailableForSessionInternal(const TSharedRef<FSessionInfo>& Session) const override
		{
			return true;
		}

		TSharedPtr<FSessionInfo> LocalSession;
	};

	const FGuid DebuggerId = FGuid::NewGuid();
	const TSharedRef<FTestSession> Session = MakeShared<FTestSession>();
	Session->InstanceId = FRemoteSessionsManager::LocalEditorSessionID;
	Session->SessionName = TEXT("LocalTransportTest");
	const TSharedRef<FTestControls> Controls = MakeShared<FTestControls>(NAME_None, Manager.ToSharedRef(), DebuggerId, LogRewindDebuggerRecordingControlsTest);
	Controls->LocalSession = Session;

	TestTrue(TEXT("Unknown capabilities leave the legacy start available"), Controls->CanStartRecordingLocalSession());
	TestTrue(TEXT("Unknown capabilities do not produce a transport refusal"), Controls->GetUnsupportedRecordingTransportReason().IsEmpty());

	Session->AdvertiseNoTransport(DebuggerId);
	TestFalse(TEXT("Known-none capabilities disable the start"), Controls->CanStartRecordingLocalSession());
	TestFalse(TEXT("Known-none capabilities provide a transport refusal"), Controls->GetUnsupportedRecordingTransportReason().IsEmpty());
	AddExpectedErrorPlain(TEXT("Session [LocalTransportTest] does not support any usable trace transport mode"),
		EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("An explicit start reports a refusal and issues no command"), Controls->StartRecordingLocalSession());
	TestFalse(TEXT("The refusal leaves no pending start"), Controls->IsStartingRecordingLocalSession());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerDirectRestartTest, "System.RewindDebugger.RecordingControls.DirectRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerDirectRestartTest::RunTest(const FString& Parameters)
{
	using namespace UE::RewindDebugger;
	using namespace UE::TraceBasedDebuggers;

	const TSharedPtr<FRemoteSessionsManager> Manager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	if (!TestTrue(TEXT("Recording sessions manager is available"), Manager.IsValid()))
	{
		return false;
	}

	const bool bCreatedDebugger = FRewindDebugger::Instance() == nullptr;
	if (bCreatedDebugger)
	{
		FRewindDebugger::Initialize();
	}
	ON_SCOPE_EXIT
	{
		if (bCreatedDebugger)
		{
			FRewindDebugger::Shutdown();
		}
	};

	FRewindDebugger& Debugger = *FRewindDebugger::Instance();
	if (Debugger.GetAnalysisSession() || !Debugger.CanOpenTrace())
	{
		AddInfo(TEXT("Skipped: the Rewind Debugger already has a session."));
		return true;
	}

	struct AUTORTFM_ENABLE FTestSession : FSessionInfo
	{
		void SetTraceGuid(FGuid Guid)
		{
			LastKnownConnectionDetails.MarkAsValid();
			LastKnownConnectionDetails.TraceGuid = Guid;
		}
	};

	struct AUTORTFM_ENABLE FTestControls : FDebuggerRecordingControls
	{
		using FDebuggerRecordingControls::FDebuggerRecordingControls;
		using FDebuggerRecordingControls::TrackLocalDirectStart;

		virtual TSharedPtr<FSessionInfo> GetLocalSessionInfo() const override
		{
			return LocalSession;
		}

		virtual bool IsRecordingSession(const FGuid& InSessionId) const override
		{
			return RecordingRemoteSessionId.IsValid() && InSessionId == RecordingRemoteSessionId;
		}

		virtual bool IsStartingRecordingRemoteSession() const override
		{
			return bIsStartingRemoteRecording;
		}

		TSharedPtr<FSessionInfo> LocalSession;
		FGuid RecordingRemoteSessionId;
		bool bIsStartingRemoteRecording = false;
	};

	const FGuid DebuggerId = FGuid::NewGuid();
	const TSharedRef<FTestControls> Controls = MakeShared<FTestControls>(NAME_None, Manager.ToSharedRef(), DebuggerId, LogRewindDebuggerRecordingControlsTest);
	const TSharedRef<FTestSession> Session = MakeShared<FTestSession>();
	Session->InstanceId = FRemoteSessionsManager::LocalEditorSessionID;
	Controls->LocalSession = Session;

	TSharedPtr<FDebuggerRecordingControls> OriginalControls = MoveTemp(Debugger.RecordingControls);
	Debugger.RecordingControls = Controls;
	ON_SCOPE_EXIT
	{
		Debugger.ClearAnalysis();
		Debugger.RecordingControls = MoveTemp(OriginalControls);
	};

	if (!TestTrue(TEXT("Direct listener opened a live trace"), Debugger.ConnectToLiveSession_Direct(Session->InstanceId)))
	{
		return false;
	}
	const TraceServices::IAnalysisSession* LiveAnalysis = Debugger.GetAnalysisSession();
	if (!TestNotNull(TEXT("The live analysis is selected"), LiveAnalysis))
	{
		return false;
	}

	Session->SetTraceGuid(FGuid::NewGuid());
	Controls->TrackLocalDirectStart(Session);
	TestTrue(TEXT("Cached details keep the restart pending"), Controls->IsStartingRecordingLocalSession());
	TestFalse(TEXT("File open is unavailable while the restart is pending"), Debugger.CanOpenTrace());
	TestFalse(TEXT("The C++ file-open entry point refuses a pending restart"), Debugger.OpenTrace(FString()));
	TestTrue(TEXT("The pending restart preserves its live analysis"), Debugger.GetAnalysisSession() == LiveAnalysis);

	Session->SetTraceGuid(FGuid::NewGuid());
	TestTrue(TEXT("Fresh details alone keep the restart pending"), Controls->IsStartingRecordingLocalSession());
	TestFalse(TEXT("Fresh details alone do not allow a file open"), Debugger.CanOpenTrace());

	Session->LastKnownRecordingState.DebuggerId = DebuggerId;
	Session->LastKnownRecordingState.RequesterId = FRemoteSessionsManager::LocalEditorSessionID;
	TestFalse(TEXT("Fresh details and ownership finish the start"), Controls->IsStartingRecordingLocalSession());
	TestFalse(TEXT("The active recording still blocks file open"), Debugger.CanOpenTrace());
	TestTrue(TEXT("The recording preserves its live analysis"), Debugger.GetAnalysisSession() == LiveAnalysis);

	Session->LastKnownRecordingState = {};
	Controls->TrackLocalDirectStart(Session);
	Controls->HandleLocalRecordingStartFailed(FText::GetEmpty());
	TestFalse(TEXT("Runtime failure clears the pending guard"), Debugger.IsStartingRecording());

	Controls->bIsStartingRemoteRecording = true;
	TestFalse(TEXT("File open is unavailable while a remote start connects"), Debugger.CanOpenTrace());
	TestFalse(TEXT("Opening a file refuses a connecting remote recording"), Debugger.OpenTrace(FString()));
	TestTrue(TEXT("The connecting remote recording preserves the analysis"), Debugger.GetAnalysisSession() == LiveAnalysis);

	Controls->bIsStartingRemoteRecording = false;
	ON_SCOPE_EXIT
	{
		Debugger.SelectedDescriptor.RemoteSessionID = Session->InstanceId;
	};
	Controls->RecordingRemoteSessionId = FGuid::NewGuid();
	Debugger.SelectedDescriptor.RemoteSessionID = Controls->RecordingRemoteSessionId;
	TestFalse(TEXT("File open is unavailable while the selected remote session records"), Debugger.CanOpenTrace());
	TestFalse(TEXT("Opening a file refuses a running remote recording"), Debugger.OpenTrace(FString()));
	TestTrue(TEXT("The running remote recording preserves the analysis"), Debugger.GetAnalysisSession() == LiveAnalysis);

	Controls->RecordingRemoteSessionId.Invalidate();
	TestTrue(TEXT("File open is available after the remote recording stops"), Debugger.CanOpenTrace());
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
