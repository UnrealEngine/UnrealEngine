// Copyright Epic Games, Inc. All Rights Reserved.

#include "EngineEditorBridge.h"

#if WITH_TRACE_BASED_DEBUGGERS

#include "Misc/App.h"

namespace UE::TraceBasedDebuggers
{

TWeakPtr<FRemoteSessionsManager> FEngineEditorBridge::SharedRemoteSessionsManager;

TSharedPtr<FRemoteSessionsManager> FEngineEditorBridge::GetSessionsManager()
{
	return SharedRemoteSessionsManager.Pin();
}

void FEngineEditorBridge::HandleRecordingStarted()
{
	BroadcastSessionStatus();

	// Create periodic status update (every 0.5 seconds)
	if (!RecordingStatusUpdateHandle.IsValid())
	{
		constexpr float UpdateInterval = 0.5f;
		RecordingStatusUpdateHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
			{
				BroadcastSessionStatus();
				return true;
			}), UpdateInterval);
	}

	// Allow derived classes to perform additional actions
	OnRecordingStartedInternal();
}

void FEngineEditorBridge::HandleRecordingStopped()
{
	// Remove periodic status update
	FTSTicker::RemoveTicker(RecordingStatusUpdateHandle);
	RecordingStatusUpdateHandle.Reset();

	BroadcastSessionStatus();

	// Allow derived classes to perform additional actions
	OnRecordingStoppedInternal();
}

void FEngineEditorBridge::BroadcastSessionStatus() const
{
	FRecordingStatusMessage StatusMessage;

	// Allow derived classes to populate the message
	BuildRecordingStatusInternal(StatusMessage);
	if (ensureMsgf(StatusMessage.DebuggerId.IsValid(), TEXT("It is mandatory to provide the debugger type identifier.")))
	{
		StatusMessage.InstanceId = FApp::GetInstanceId();
		RemoteSessionsManager->PublishMessage(StatusMessage);
	}
}

void FEngineEditorBridge::SetDataRelayTransportInstance(const TSharedPtr<IDataRelayTransport>& InExternalTraceRelayInstance)
{
	if (!ensure(!RelayTraceDataTransportInstance))
	{
		UE_LOG_REF(LogCategory, Error, TEXT("An external relay instance was already set. This cannot be changed afterwards. Ignoring set request..."));
		return;
	}

	RelayTraceDataTransportInstance = InExternalTraceRelayInstance;
}

FEngineEditorBridge::FEngineEditorBridge(const FLogCategoryBase& LogCategory)
	: LogCategory(LogCategory)
{
}

void FEngineEditorBridge::Initialize()
{
	RemoteSessionsManager = SharedRemoteSessionsManager.IsValid() ? SharedRemoteSessionsManager.Pin().ToSharedRef() : MakeShared<FRemoteSessionsManager>();
	if (!SharedRemoteSessionsManager.IsValid())
	{
		SharedRemoteSessionsManager = RemoteSessionsManager;
	}

	// Allow derived classes to perform their initialization
	OnInitializeInternal();

	bIsInitialized = true;

	InitializedDelegate.Broadcast();
}

void FEngineEditorBridge::RegisterRemoteSessionsHandler(TSharedRef<IRemoteSessionsHandler> Handler)
{
	ensureMsgf(!RemoteSessionsHandler.IsValid(), TEXT("Handler already registered."));
	RemoteSessionsHandler = Handler;
	if (TSharedPtr<FRemoteSessionsManager> SessionsManager = GetSessionsManager())
	{
		SessionsManager->RegisterExternalHandler(Handler);
	}
}

void FEngineEditorBridge::TearDown()
{
	if (RelayTraceDataTransportInstance)
	{
		RelayTraceDataTransportInstance->Shutdown();
	}

	FTSTicker::RemoveTicker(RecordingStatusUpdateHandle);
	RecordingStatusUpdateHandle.Reset();

	// Allow derived classes to perform their cleanup
	OnTearDownInternal();

	if (RemoteSessionsHandler)
	{
		if (TSharedPtr<FRemoteSessionsManager> SessionsManager = GetSessionsManager())
		{
			SessionsManager->UnregisterExternalHandler(RemoteSessionsHandler.ToSharedRef());
		}
	}

	bIsInitialized = false;
}

} // namespace UE::TraceBasedDebuggers
#endif // WITH_TRACE_BASED_DEBUGGERS
