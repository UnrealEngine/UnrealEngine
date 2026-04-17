// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerRecordingControls.h"

#include "RewindDebugger.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerModule.h"
#include "RewindDebuggerRemoteSessionsHandler.h"
#include "RewindDebuggerSettings.h"
#include "RewindDebuggerStyle.h"
#include "SessionInfo.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerRecordingControls"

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
	if (const TSharedPtr<FSessionInfo> SessionInfo = GetLocalSessionInfo())
	{
		return SessionInfo->IsRecording(DebuggerGuid);
	}

	return false;
}

TSharedPtr<TraceBasedDebuggers::FSessionInfo> FDebuggerRecordingControls::GetLocalSessionInfo() const
{
	using namespace UE::TraceBasedDebuggers;
	TSharedPtr<FSessionInfo> LocalSessionInfo;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = RemoteSessionManagerWeakPtr.Pin())
	{
		RemoteSessionManager->EnumerateActiveSessions([&LocalSessionInfo](const TSharedRef<FSessionInfo>& InSessionInfoRef)
			{
				bool bKeepIterating = true;
				if (InSessionInfoRef->SessionName == FRemoteSessionsManager::LocalEditorSessionName)
				{
					LocalSessionInfo = InSessionInfoRef;
					bKeepIterating = false;
				}
				return bKeepIterating;
			});
	}

	return LocalSessionInfo;
}

void FDebuggerRecordingControls::AddToMenuInternal(FToolMenuSection& InSection)
{
	InSection.AddEntry(FToolMenuEntry::InitToolBarButton("Open Folder",
		FUIAction(
			FExecuteAction::CreateSPLambda(this,
				[this]()
				{
					FPlatformProcess::ExploreFolder(*GetSaveDirPath());
				}
			),
			FCanExecuteAction()
		),
		FText::GetEmpty(),
		LOCTEXT("OpenRecordingsFolderTooltip", "Open trace analysis recordings folder"),
		FSlateIcon(FRewindDebuggerStyle::Get().GetStyleSetName(), "RewindDebugger.OpenRecordingDirectory")
	));

	InSection.AddEntry(FToolMenuEntry::InitToolBarButton("Delete all old recordings",
		FUIAction(
			FExecuteAction::CreateSPLambda(this,
				[this]()
				{
					const FString Dir = GetSaveDirPath();
					if (Dir.Len() > 0)
					{
						TArray<FString> Files;
						IFileManager::Get().FindFiles(Files, *Dir, TEXT("utrace"));
						for (const FString& File : Files)
						{
							const FString FullPath = FString::Printf(TEXT("%s/%s"), *Dir, *File);
							IFileManager::Get().Delete(*FullPath);
						}
					}
				}
			),
			FCanExecuteAction()
		),
		FText::GetEmpty(),
		LOCTEXT("DeleteAllRecordingsTooltip", "Delete all old trace analysis files"),
		FSlateIcon(FRewindDebuggerStyle::Get().GetStyleSetName(), "RewindDebugger.DeleteOldTraces")
	));
}

FString FDebuggerRecordingControls::GetSaveDirPath() const
{
	if (const TSharedPtr<TraceBasedDebuggers::FTraceSessionsManager> TraceSessionsManager = FRewindDebuggerModule::Get().GetTraceSessionsManager())
	{
		return TraceSessionsManager->GetSaveDirPath();
	}
	return TEXT("");
}

bool FDebuggerRecordingControls::CanStartRecordingLocalSession() const
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FSessionInfo> LocalSessionInfo = GetLocalSessionInfo();
	return LocalSessionInfo
		&& !LocalSessionInfo->IsRecording(DebuggerGuid)
		&& IsRecordingAvailableForSessionInternal(LocalSessionInfo.ToSharedRef());
}

void FDebuggerRecordingControls::StartRecordingLocalSession()
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FSessionInfo> LocalSessionInfo = GetLocalSessionInfo())
	{
		if (!LocalSessionInfo->IsRecording(DebuggerGuid))
		{
			ToggleRecordingState(LocalSessionInfo.ToSharedRef());
		}

		SelectTargetSession(LocalSessionInfo->InstanceId);
	}
}

void FDebuggerRecordingControls::StopRecordingLocalSession()
{
	using namespace TraceBasedDebuggers;
	const TSharedPtr<FSessionInfo> LocalSessionInfo = GetLocalSessionInfo();
	if (LocalSessionInfo
		&& LocalSessionInfo->IsRecording(DebuggerGuid))
	{
		ToggleRecordingState(LocalSessionInfo.ToSharedRef());
	}
}

UE::TraceBasedDebuggers::ETraceTransportMode FDebuggerRecordingControls::GetTransportModeOverrideForTargetTypeInternal(const EBuildTargetType InBuildTarget) const
{
	return URewindDebuggerSettings::Get().GetTransportModeForTargetType(InBuildTarget);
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

bool FDebuggerRecordingControls::IsRecordingAvailableForSessionInternal(const TSharedRef<TraceBasedDebuggers::FSessionInfo>& InSessionInfo) const
{
	if (InSessionInfo->BuildTargetType != EBuildTargetType::Editor)
	{
		return true;
	}

	return FRewindDebugger::Instance()->IsPIEStarted()
		|| URewindDebuggerSettings::Get().bAllowRecordingWithoutPIE;
}

bool FDebuggerRecordingControls::ShouldFilterOutSessionInternal(const TSharedRef<TraceBasedDebuggers::FSessionInfo>& InSessionInfo) const
{
	// Do not allow users to see and start recordings in other Editor processes (locally or on the network)
	return (InSessionInfo->InstanceId != TraceBasedDebuggers::FRemoteSessionsManager::LocalEditorSessionID
		&& InSessionInfo->BuildTargetType == EBuildTargetType::Editor);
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
	FRewindDebugger::Instance()->ClearAnalysisSessionLinkedToRemoteSessionID(InSessionId);
#endif
}

const TraceBasedDebuggers::FTraceSessionDescriptor& FDebuggerRecordingControls::GetCurrentSessionDescriptorInternal()
{
#if UE_WITH_TRACE_BASED_DEBUGGERS_ANALYSIS
	return FRewindDebugger::Instance()->GetCurrentSessionDescriptor();
#endif
}

} // UE::RewindDebugger

#undef LOCTEXT_NAMESPACE