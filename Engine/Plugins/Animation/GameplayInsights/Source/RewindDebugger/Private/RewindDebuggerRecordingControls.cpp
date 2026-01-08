// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerRecordingControls.h"

#include "RewindDebugger.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerRemoteSessionsHandler.h"
#include "RewindDebuggerStyle.h"
#include "SessionInfo.h"

namespace UE::RewindDebugger
{

FDebuggerRecordingControls::FDebuggerRecordingControls(const FName& InStatusBarId
	, const TSharedRef<TraceBasedDebuggers::FRemoteSessionsManager>& InRemoteSessionManager
	, const FGuid& InDebuggerId
	, const FLogCategoryBase& InLogCategory)
	: FRecordingControls(InStatusBarId, InRemoteSessionManager, InDebuggerId, InLogCategory)
{
	StartRecordingBrush = FRewindDebuggerStyle::Get().GetBrush("RewindDebugger.StartRecording");
	StopRecordingBrush = FRewindDebuggerStyle::Get().GetBrush("RewindDebugger.StopRecording");
	RecordingSessionIcon = FSlateIcon("RewindDebuggerStyle", FName("RewindDebugger.StartRecording"), FName("RewindDebugger.StartRecording"));

#if WITH_TRACE_BASED_DEBUGGERS
	TraceRelayTransportInstanceWeakPtr = FRewindDebuggerEngineEditorBridge::Get().GetTraceRelayTransportInstance().ToWeakPtr();
#endif
}

bool FDebuggerRecordingControls::IsRecordingLocalSession() const
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo())
	{
		return (SessionInfo->SessionName == FRemoteSessionsManager::LocalEditorSessionName
			&& SessionInfo->IsRecording(DebuggerGuid));
	}

	return false;
}

bool FDebuggerRecordingControls::CanStartRecording() const
{
	return !IsRecording() && IsRecordingToggleButtonEnabled();
}

void FDebuggerRecordingControls::StartRecording()
{
	if (!IsRecording())
	{
		ToggleRecordingState();
	}
}

bool FDebuggerRecordingControls::CanStopRecording() const
{
	return IsRecording() && IsRecordingToggleButtonEnabled();
}

void FDebuggerRecordingControls::StopRecording()
{
	if (IsRecording())
	{
		ToggleRecordingState();
	}
}

bool FDebuggerRecordingControls::ConnectToLiveSession_RelayInternal(const FGuid& InSessionId)
{
#if UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
	return FRewindDebugger::Instance()->ConnectToLiveSession_Relay(InSessionId);
#else
	return false;
#endif
}

bool FDebuggerRecordingControls::ConnectToLiveSession_DirectInternal(const FGuid& InSessionId)
{
#if UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
	return FRewindDebugger::Instance()->ConnectToLiveSession_Direct(InSessionId);
#else
	return false;
#endif
}

bool FDebuggerRecordingControls::IsRecordingToggleButtonEnabledInternal(const TSharedRef<TraceBasedDebuggers::FSessionInfo>& InSessionInfo) const
{
	return (InSessionInfo->BuildTargetType == EBuildTargetType::Editor
			&& (FRewindDebugger::Instance()->IsPIESimulating() || FRewindDebugger::Instance()->IsRecording()))
		|| InSessionInfo->BuildTargetType != EBuildTargetType::Editor;
}

TNotNull<TUniquePtr<TraceBasedDebuggers::FStartRecordingCommandMessage>> FDebuggerRecordingControls::BuildStartRecordingParamsInternal()
{
	return MakeUnique<FStartRecordingCommand>();
}

void FDebuggerRecordingControls::SendStartRecordingCommandInternal(const FMessageAddress& InAddress, TUniquePtr<TraceBasedDebuggers::FStartRecordingCommandMessage> InStartRecordingCommand)
{
	if (const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> SessionsManager = RemoteSessionManagerWeakPtr.Pin())
	{
		const FStartRecordingCommand* StartRecordingCommand = static_cast<FStartRecordingCommand*>(InStartRecordingCommand.Get());
		SessionsManager->SendCommand(InAddress, *StartRecordingCommand);
	}
}

void FDebuggerRecordingControls::SendStopRecordingCommandInternal(const FMessageAddress& InAddress)
{
	if (const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> SessionsManager = RemoteSessionManagerWeakPtr.Pin())
	{
		SessionsManager->SendCommand(InAddress, FStopRecordingCommand{});
	}
}

void FDebuggerRecordingControls::OnToggleRecordingStateInternal(const TSharedRef<TraceBasedDebuggers::FSessionInfo>& InSessionInfo)
{
	ToggleSingleSessionRecordingState(InSessionInfo);
}

void FDebuggerRecordingControls::CloseSessionByRemoteSessionIDInternal(const FGuid& InSessionId)
{
#if UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
	FRewindDebugger::Instance()->CloseSessionByRemoteSessionID(InSessionId);
#endif
}

const TraceBasedDebuggers::FTraceSessionDescriptor& FDebuggerRecordingControls::GetCurrentSessionDescriptorInternal()
{
#if UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
	return FRewindDebugger::Instance()->GetCurrentSessionDescriptor();
#endif
}

void FDebuggerRecordingControls::OnRecordingStopped()
{
	FRewindDebugger::Instance()->OnRecordingStopped();
}

void FDebuggerRecordingControls::OnRecordingStarted()
{
	FRewindDebugger::Instance()->OnRecordingStarted();
}
} // UE::RewindDebugger