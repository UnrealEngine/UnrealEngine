// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRecordingControl.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IMessageBus.h"
#include "IMessageContext.h"
#include "IMessagingModule.h"
#include "Internationalization/Text.h"
#include "ILevelEditor.h"
#include "IRewindDebugger.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"
#include "Misc/EnumClassFlags.h"
#include "Modules/ModuleManager.h"
#include "NavigationPolygonRecordingLocalControl.h"
#include "NavigationRewindSettings.h"
#include "NavigationRewindRenderingComponent.h"
#include "RemoteSessionsManager.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "SessionInfo.h"
#include "SLevelViewport.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogNavigationRecording, Log, All);

namespace UE::Navigation::Rewind
{
	static void LogReadback(const FNavigationPolygonRecordingStatusMessage& Message)
	{
		if (UE_LOG_ACTIVE(LogNavigationRecording, Display))
		{
			UE_LOGF(LogNavigationRecording, Display,
				"NavigationPolygons instance=%ls request=%ls result=%d reason=%d revision=%llu available=%d enabled=%d started=%d window_tiles=%d bandwidth_bytes=%d",
				*Message.InstanceId.ToString(), *Message.RequestId.ToString(),
				static_cast<int32>(Message.Result), static_cast<int32>(Message.Reason),
				Message.StateRevision, Message.bChannelAvailable, Message.bChannelEnabled,
				Message.bRecordingStarted, Message.PolygonWindowTiles, Message.PolygonBytesPerSecond);
		}
	}
}

FNavigationPolygonControlClient::FNavigationPolygonControlClient(
	TFunction<double()> InClock, FSend InSend)
	: Clock(MoveTemp(InClock))
	, SendRequest(MoveTemp(InSend))
{
}

void FNavigationPolygonControlClient::Invalidate()
{
	++Generation;
	Status.bConfirmed = false;
	Status.bEnabled = false;
	Status.bPending = false;
	Status.State = ENavigationPolygonControlState::Unknown;
	Status.Reason = ENavigationPolygonRecordingReason::None;
	Status.RequestId.Invalidate();
	Pending.RequestId.Invalidate();
	MutationRequestId.Invalidate();
}

void FNavigationPolygonControlClient::Select(FGuid InstanceId)
{
	if (Status.InstanceId == InstanceId || bShutdown)
	{
		return;
	}

	Invalidate();
	Status = FNavigationPolygonControlStatus();
	Status.InstanceId = InstanceId;
	bHasPreference = false;
	bNeedsMutation = false;
	bRecoveryRequired = false;
	if (InstanceId.IsValid())
	{
		Begin(false);
	}
}

void FNavigationPolygonControlClient::TransportChanged(bool bAvailable)
{
	if (bShutdown)
	{
		return;
	}

	Invalidate();
	bTransportAvailable = bAvailable;
	bRecoveryRequired = true;
	bNeedsMutation = bHasPreference;
	// A bus rebuild does not restart the process's monotonic revision.
	if (Status.InstanceId.IsValid())
	{
		Begin(false);
	}
}

void FNavigationPolygonControlClient::Begin(bool bMutation, bool bLimitsOnly)
{
	const bool bMutates = bMutation || bLimitsOnly;
	if (bMutates)
	{
		bNeedsMutation = false;
	}

	PendingPreferenceRevision = PreferenceRevision;
	PendingStateRevision = Status.StateRevision;
	Pending = FNavigationPolygonRecordingRequestMessage();
	Pending.RequestId = FGuid::NewGuid();
	Pending.InstanceId = Status.InstanceId;
	Pending.RuntimeId = !bMutates && bRecoveryRequired ? FGuid() : Status.RuntimeId;
	Pending.SessionId = !bMutates && bRecoveryRequired ? FGuid() : Status.SessionId;
	Pending.bSetEnabled = bMutation;
	Pending.bEnabled = Status.bDesiredEnabled;
	Pending.bSetRecordingLimits = bMutates;
	Pending.PolygonWindowTiles = PolygonWindowTiles;
	Pending.PolygonBytesPerSecond = PolygonBytesPerSecond;
	Pending.ControlClientId = ControlClientId;
	Pending.ControlEpoch = Status.ControlEpoch;
	Pending.MutationSequence = bMutates ? ++MutationSequence : 0;
	Status.RequestId = Pending.RequestId;
	Status.bPending = true;
	Status.State = ENavigationPolygonControlState::Pending;
	Status.bConfirmed = false;
	Status.bEnabled = false;
	Status.Reason = ENavigationPolygonRecordingReason::None;
	StartedAt = Clock();
	Sends = 0;
	Send();
}

void FNavigationPolygonControlClient::Send()
{
	if (!bTransportAvailable || !Status.bPending || Sends >= 3)
	{
		return;
	}

	++Sends;
	SendRequest(Pending);
}

bool FNavigationPolygonControlClient::SetDesired(bool bEnabled)
{
	if (bShutdown || !Status.InstanceId.IsValid())
	{
		return false;
	}

	Tick();
	Status.bDesiredEnabled = bEnabled;
	++PreferenceRevision;
	bHasPreference = true;
	bNeedsMutation = true;
	if (!Status.bPending)
	{
		Begin(!bRecoveryRequired && Status.SessionId.IsValid());
	}

	return true;
}

void FNavigationPolygonControlClient::SetRecordingLimits(int32 WindowTiles, int32 BytesPerSecond)
{
	if (bShutdown || (PolygonWindowTiles == WindowTiles && PolygonBytesPerSecond == BytesPerSecond))
	{
		return;
	}

	PolygonWindowTiles = WindowTiles;
	PolygonBytesPerSecond = BytesPerSecond;
	++PreferenceRevision;
	bNeedsMutation |= bHasPreference || Status.bEnabled;
	if (bNeedsMutation && !Status.bPending && Status.InstanceId.IsValid())
	{
		const bool bCanMutate = !bRecoveryRequired && Status.SessionId.IsValid();
		Begin(bCanMutate && bHasPreference, bCanMutate && !bHasPreference);
	}
}

void FNavigationPolygonControlClient::Query(bool bReapplyDesired)
{
	if (bShutdown || !Status.InstanceId.IsValid())
	{
		return;
	}

	Tick();
	bNeedsMutation |= bReapplyDesired && bHasPreference;
	if (!Status.bPending)
	{
		Begin(false);
	}
}

void FNavigationPolygonControlClient::Tick()
{
	if (bShutdown || !Status.bPending)
	{
		return;
	}

	const double Elapsed = Clock() - StartedAt;
	if (Elapsed >= 10.)
	{
		Status.bPending = false;
		Status.bConfirmed = false;
		Status.bEnabled = false;
		Status.State = ENavigationPolygonControlState::TimedOut;
		const bool bNewPreference = bNeedsMutation && PreferenceRevision != PendingPreferenceRevision;
		bRecoveryRequired = true;
		Pending.RequestId.Invalidate();
		MutationRequestId.Invalidate();
		if (UE_LOG_ACTIVE(LogNavigationRecording, Display))
		{
			UE_LOGF(LogNavigationRecording, Display,
				"Polygon recording control unavailable: no compatible response; state unknown instance=%ls request=%ls sends=%d",
				*Status.InstanceId.ToString(), *Status.RequestId.ToString(), Sends);
		}
		if (bNewPreference && bTransportAvailable)
		{
			Begin(false);
		}

		return;
	}

	const double NextSend = Sends == 0 ? 0. : Sends == 1 ? 1. : 3.;
	if (Sends < 3 && Elapsed >= NextSend)
	{
		Send();
	}
}

void FNavigationPolygonControlClient::Receive(
	const FNavigationPolygonRecordingStatusMessage& Message, uint64 ExpectedGeneration)
{
	if (bShutdown || ExpectedGeneration != Generation || !Status.InstanceId.IsValid())
	{
		return;
	}

	if (Status.bPending && Clock() - StartedAt >= 10.)
	{
		Tick();
	}

	const bool bPendingMatch = Status.bPending && Message.RequestId == Pending.RequestId;
	const bool bMutationMatch = MutationRequestId.IsValid() && Message.RequestId == MutationRequestId;
	// Requests are published to every runtime on the bus, so other processes (including this editor's own runtime)
	// reject them; only the selected instance's reply decides the request.
	const bool bExternalStatus = !bPendingMatch && !bMutationMatch
		&& Message.RequestId != Status.RequestId && Status.SessionId.IsValid()
		&& Message.SessionId == Status.SessionId && Message.RuntimeId == Status.RuntimeId
		&& Message.Result == ENavigationPolygonRecordingResult::Accepted;
	if ((!bPendingMatch && !bMutationMatch && !bExternalStatus) || Message.InstanceId != Status.InstanceId)
	{
		return;
	}

	const bool bBootstrap = bPendingMatch && !Pending.bSetEnabled && !Pending.bSetRecordingLimits && !Pending.SessionId.IsValid();
	if (!Message.SessionId.IsValid() || !Message.RuntimeId.IsValid()
		|| (!bBootstrap && Message.RuntimeId != Status.RuntimeId)
		|| (!bBootstrap && Status.SessionId.IsValid() && Message.SessionId != Status.SessionId)
		|| Message.Reason == ENavigationPolygonRecordingReason::IdentityMismatch)
	{
		if (bPendingMatch)
		{
			Status.bPending = false;
			Status.bConfirmed = false;
			Status.bEnabled = false;
			Status.State = ENavigationPolygonControlState::Failed;
			Status.Reason = ENavigationPolygonRecordingReason::IdentityMismatch;
			bRecoveryRequired = true;
			Pending.RequestId.Invalidate();
			UE::Navigation::Rewind::LogReadback(Message);
			bNeedsMutation = bHasPreference && PreferenceRevision != PendingPreferenceRevision;
			if (bNeedsMutation)
			{
				Begin(false);
			}
		}

		return;
	}

	const bool bStale = Message.SessionId == Status.SessionId && Message.RuntimeId == Status.RuntimeId
		&& Message.StateRevision <= Status.StateRevision
		&& !(bBootstrap && Status.StateRevision == PendingStateRevision);
	const bool bPendingRejection = bPendingMatch && Message.Result == ENavigationPolygonRecordingResult::Rejected;
	if (bStale && !bPendingRejection && (!bPendingMatch || (Pending.bSetEnabled && Message.StateRevision <= PendingStateRevision)))
	{
		return;
	}

	const bool bNewControlEpoch = !bStale && Message.ControlEpoch != Status.ControlEpoch;
	bool bNeedsDefaultLimits = false;
	if (!bStale)
	{
		Status.SessionId = Message.SessionId;
		Status.RuntimeId = Message.RuntimeId;
		Status.ControlEpoch = Message.ControlEpoch;
		if (!bHasPreference && Message.Result == ENavigationPolygonRecordingResult::Accepted)
		{
			Status.bDesiredEnabled = Message.bDesiredEnabled || (Message.bRecordPolygonsByDefault && !Message.bRecordingStarted);
			if (Message.bDesiredEnabled && Message.bChannelAvailable && Message.bChannelEnabled && Message.bRecordingStarted
				&& (Message.PolygonWindowTiles != PolygonWindowTiles || Message.PolygonBytesPerSecond != PolygonBytesPerSecond))
			{
				bNeedsDefaultLimits = true;
			}
		}

		Status.StateRevision = Message.StateRevision;
		Status.Reason = Message.Reason;
		Status.bConfirmed = Message.bChannelAvailable;
		Status.bEnabled = Message.bChannelAvailable && Message.bChannelEnabled
			&& Message.bRecordingStarted;
		if (Message.Result == ENavigationPolygonRecordingResult::Unavailable)
		{
			Status.bConfirmed = false;
			Status.bEnabled = false;
			Status.State = Message.Reason == ENavigationPolygonRecordingReason::ChannelUnavailable
				|| Message.Reason == ENavigationPolygonRecordingReason::RecordingUnavailable ?
				ENavigationPolygonControlState::Unsupported : ENavigationPolygonControlState::Unknown;
		}
		else if (Message.Result == ENavigationPolygonRecordingResult::Rejected)
		{
			Status.State = ENavigationPolygonControlState::Failed;
		}
		else if (!Message.bChannelAvailable)
		{
			Status.State = ENavigationPolygonControlState::Unknown;
		}
		else if (Status.bEnabled)
		{
			Status.State = ENavigationPolygonControlState::On;
		}
		else if (Message.bChannelEnabled)
		{
			Status.bConfirmed = false;
			Status.State = ENavigationPolygonControlState::Unknown;
		}
		else if (Message.bDesiredEnabled && !Message.bRecordingStarted
			&& Message.Reason == ENavigationPolygonRecordingReason::AwaitingRecording)
		{
			Status.State = ENavigationPolygonControlState::Armed;
		}
		else if (!bHasPreference && Message.Result == ENavigationPolygonRecordingResult::Accepted
			&& Message.bRecordPolygonsByDefault && !Message.bRecordingStarted)
		{
			Status.State = ENavigationPolygonControlState::Armed;
		}
		else
		{
			Status.State = ENavigationPolygonControlState::Off;
		}
		ConfirmedState = Status.State;
		bConfirmedReadback = Status.bConfirmed;
		bConfirmedEnabled = Status.bEnabled;
	}
	else if (bPendingRejection)
	{
		Status.State = ENavigationPolygonControlState::Failed;
		Status.Reason = Message.Reason;
		Status.bConfirmed = false;
	}

	if (bNeedsDefaultLimits && Status.bPending && Pending.bSetRecordingLimits && !Pending.bSetEnabled)
	{
		bNeedsMutation = true;
	}

	UE::Navigation::Rewind::LogReadback(Message);
	if (!bPendingMatch)
	{
		// Lifecycle readbacks cannot settle a newer operation.
		if (Status.bPending)
		{
			Status.State = ENavigationPolygonControlState::Pending;
		}
		else if (bNeedsDefaultLimits && bTransportAvailable)
		{
			Begin(false, true);
		}

		return;
	}

	const bool bMutation = Pending.bSetEnabled;
	const bool bSentDesired = Pending.bEnabled;
	Status.bPending = false;
	if (bStale && !bPendingRejection)
	{
		Status.State = ConfirmedState;
		Status.bConfirmed = bConfirmedReadback;
		Status.bEnabled = bConfirmedEnabled;
	}
	Pending.RequestId.Invalidate();
	const bool bAccepted = !bPendingRejection && (bStale ? Status.bConfirmed :
		Message.Result == ENavigationPolygonRecordingResult::Accepted && Message.bChannelAvailable);
	if (!bAccepted)
	{
		if (bPendingRejection && bNewControlEpoch
			&& Message.Reason == ENavigationPolygonRecordingReason::ControlCapacity && bHasPreference)
		{
			bRecoveryRequired = false;
			Begin(true);
			return;
		}

		bNeedsMutation = bHasPreference && PreferenceRevision != PendingPreferenceRevision;
		bRecoveryRequired = true;
		if (bNeedsMutation)
		{
			Begin(false);
		}
	}
	else
	{
		bRecoveryRequired = false;
		if (bMutation)
		{
			MutationRequestId = Message.RequestId;
			bNeedsMutation |= bSentDesired != Status.bDesiredEnabled;
		}

		if (bNeedsMutation)
		{
			Begin(bHasPreference, !bHasPreference);
		}
		else if (bNeedsDefaultLimits)
		{
			Begin(false, true);
		}
	}

}

const FNavigationPolygonControlStatus& FNavigationPolygonControlClient::GetStatus() const
{
	return Status;
}

uint64 FNavigationPolygonControlClient::GetGeneration() const
{
	return Generation;
}

void FNavigationPolygonControlClient::Shutdown()
{
	Invalidate();
	bShutdown = true;
	bTransportAvailable = false;
}

FNavigationCameraViewpointSender::FNavigationCameraViewpointSender(FSend InSend)
	: SendViewpoint(MoveTemp(InSend))
{
}

void FNavigationCameraViewpointSender::Release()
{
	if (!bSent)
	{
		return;
	}

	FNavigationPolygonRecordingViewpointMessage Viewpoint;
	Viewpoint.SessionId = TargetSessionId;
	Viewpoint.InstanceId = TargetInstanceId;
	Viewpoint.RuntimeId = TargetRuntimeId;
	Viewpoint.EditorInstanceId = FApp::GetInstanceId();
	Viewpoint.Location = SentLocation;
	Viewpoint.LifetimeSeconds = 0.f;
	bSent = false;
	SendViewpoint(Viewpoint);
}

void FNavigationCameraViewpointSender::Tick(double Now, double Interval,
	const FNavigationPolygonControlStatus& Status, const TOptional<FVector>& CameraLocation)
{
	if (Interval <= 0. || !CameraLocation.IsSet() || Status.State != ENavigationPolygonControlState::On
		|| !Status.InstanceId.IsValid() || !Status.SessionId.IsValid() || !Status.RuntimeId.IsValid())
	{
		Release();

		return;
	}

	if (bSent && (Status.InstanceId != TargetInstanceId || Status.SessionId != TargetSessionId || Status.RuntimeId != TargetRuntimeId))
	{
		Release();
	}

	Interval = FMath::Max(Interval, ControllerTickInterval);
	const bool bNewTarget = !bSent || Status.InstanceId != TargetInstanceId || Status.SessionId != TargetSessionId
		|| Status.RuntimeId != TargetRuntimeId;
	const double Elapsed = Now - SentAt;
	const bool bMoved = FVector::DistSquared(*CameraLocation, SentLocation) > FMath::Square(MinimumMove);
	if (!bNewTarget && Interval == SentInterval
		&& (Elapsed < Interval || (!bMoved && Elapsed < Interval * RefreshIntervals)))
	{
		return;
	}

	FNavigationPolygonRecordingViewpointMessage Viewpoint;
	Viewpoint.SessionId = Status.SessionId;
	Viewpoint.InstanceId = Status.InstanceId;
	Viewpoint.RuntimeId = Status.RuntimeId;
	Viewpoint.EditorInstanceId = FApp::GetInstanceId();
	Viewpoint.Location = *CameraLocation;
	Viewpoint.LifetimeSeconds = static_cast<float>(Interval * LifetimeIntervals);
	TargetInstanceId = Status.InstanceId;
	TargetSessionId = Status.SessionId;
	TargetRuntimeId = Status.RuntimeId;
	SentLocation = *CameraLocation;
	SentAt = Now;
	SentInterval = Interval;
	bSent = true;
	SendViewpoint(Viewpoint);
}

namespace UE::Navigation::Rewind
{
	using UE::TraceBasedDebuggers::FRemoteSessionsManager;
	using UE::TraceBasedDebuggers::FSessionInfo;

	class FRecordingTransport : public TSharedFromThis<FRecordingTransport>
	{
	public:
		explicit FRecordingTransport(TFunction<double()> InClock = []()
			{
				return FPlatformTime::Seconds();
			})
			: Client(MoveTemp(InClock),
				[this](const FNavigationPolygonRecordingRequestMessage& Request)
				{
					Publish(Request);
				})
			, ViewpointSender([this](const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
				{
					PublishViewpoint(Viewpoint);
				})
		{
		}

		~FRecordingTransport()
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		}

		void InitializeLocal()
		{
			const TWeakPtr<FRecordingTransport> WeakOwner = AsShared();
			LocalStatusHandle = UE::NavigationInsights::OnLocalPolygonRecordingStatus().AddLambda(
				[WeakOwner](const FNavigationPolygonRecordingStatusMessage& Message)
				{
					const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
					if (!Owner || Owner->bShutdown || !Owner->bLocalTarget)
					{
						return;
					}

					const uint64 ClientEpoch = Owner->Client.GetGeneration();
					AsyncTask(ENamedThreads::GameThread, [WeakOwner, ClientEpoch, Message]()
					{
						if (const TSharedPtr<FRecordingTransport> Current = WeakOwner.Pin();
							Current && !Current->bShutdown && Current->bLocalTarget)
						{
							Current->Observe(IRewindDebugger::Instance());
							Current->Receive(Message, ClientEpoch);
						}
					});
				});

			const auto MessagingChanged = [WeakOwner](TWeakPtr<IMessageBus, ESPMode::ThreadSafe>)
			{
				AsyncTask(ENamedThreads::GameThread, [WeakOwner]()
				{
					if (const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
						Owner && !Owner->bShutdown)
					{
						Owner->Observe(IRewindDebugger::Instance());
					Owner->Refresh();
					}
				});
			};
			IMessagingModule& Messaging = IMessagingModule::Get();
			BusStartupHandle = Messaging.OnMessageBusStartup().AddLambda(MessagingChanged);
			BusShutdownHandle = Messaging.OnMessageBusShutdown().AddLambda(MessagingChanged);
			ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda(
				[WeakOwner](FName ModuleName, EModuleChangeReason)
				{
					if (ModuleName == FName("RewindDebugger") || ModuleName == FName("RewindDebuggerRuntime"))
					{
						AsyncTask(ENamedThreads::GameThread, [WeakOwner]()
						{
							if (const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
								Owner && !Owner->bShutdown)
							{
								Owner->Refresh();
								Owner->Observe(IRewindDebugger::Instance());
							}
						});
					}
				});
		}

		void Publish(const FNavigationPolygonRecordingRequestMessage& Request)
		{
			if (Request.InstanceId == FApp::GetInstanceId() && bLocalTarget)
			{
				FNavigationPolygonRecordingRequestMessage LocalRequest = Request;
				if (!LocalRequest.bSetEnabled && !LocalRequest.SessionId.IsValid())
				{
					LocalRequest.SessionId = FApp::GetSessionId();
				}

				const uint64 ClientEpoch = Client.GetGeneration();
				const FNavigationPolygonRecordingStatusMessage Reply =
					UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(LocalRequest);
				Receive(Reply, ClientEpoch);

				return;
			}

			PublishOnBus(Request);
		}

		void PublishViewpoint(const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
		{
			if (Viewpoint.InstanceId == FApp::GetInstanceId() && bLocalTarget)
			{
				UE::NavigationInsights::ApplyLocalPolygonRecordingViewpoint(Viewpoint);

				return;
			}

			PublishOnBus(Viewpoint);
		}

		template <typename MessageType>
		void PublishOnBus(const MessageType& Message)
		{
			const TSharedPtr<FRemoteSessionsManager> PinnedManager = Manager.Pin();
			const TSharedPtr<FMessageEndpoint> PinnedManagerEndpoint = PinnedManager ?
				PinnedManager->GetMessageBusEndPoint().Pin() : nullptr;
			const TSharedPtr<IMessageBus> ManagerBus = PinnedManager ?
				PinnedManager->GetMessageBusInstance().Pin() : nullptr;
			const TSharedPtr<IMessageBus> PinnedBus = Bus.Pin();
			if (PinnedManager && PinnedManagerEndpoint && ManagerBus && ManagerBus == PinnedBus)
			{
				PinnedManager->PublishMessage(Message);
			}
			else if (Endpoint && PinnedBus && (!ManagerBus || ManagerBus == PinnedBus))
			{
				Endpoint->Publish(FMessageEndpoint::MakeMessage<MessageType>(Message), EMessageScope::Network);
			}
		}

		void RemoveManager()
		{
			++BindingGeneration;
			if (const TSharedPtr<FRemoteSessionsManager> PinnedManager = Manager.Pin())
			{
				PinnedManager->OnMessagingInitialized().Remove(MessagingHandle);
				PinnedManager->OnSessionRecordingStarted().Remove(StartedHandle);
				PinnedManager->OnSessionRecordingStopped().Remove(StoppedHandle);
				PinnedManager->OnSessionExpired().Remove(ExpiredHandle);
			}

			Manager.Reset();
			bHadManager = false;
			MessagingHandle.Reset();
			StartedHandle.Reset();
			StoppedHandle.Reset();
			ExpiredHandle.Reset();
		}

		void ResetEndpoint()
		{
			FNavigationRewindCallbackScope CallbackScope(
				FNavigationRewindCallbackScope::ECallback::ControllerReset);
			++EndpointGeneration;
			if (Endpoint)
			{
				Endpoint->Disable();
				FMessageEndpoint::SafeRelease(Endpoint);
			}

			Bus.Reset();
			ManagerEndpoint.Reset();
			bHadBus = false;
			bHadManagerEndpoint = false;
		}

		void BindManager(const TSharedPtr<FRemoteSessionsManager>& NewManager)
		{
			RemoveManager();
			Manager = NewManager;
			bHadManager = NewManager.IsValid();
			if (!NewManager)
			{
				return;
			}

			const TWeakPtr<FRecordingTransport> WeakOwner = AsShared();
			const uint64 BindingEpoch = BindingGeneration;
			MessagingHandle = NewManager->OnMessagingInitialized().AddLambda(
				[WeakOwner, BindingEpoch](TSharedPtr<IMessageBus>, TSharedPtr<FMessageEndpoint>)
				{
					AsyncTask(ENamedThreads::GameThread, [WeakOwner, BindingEpoch]()
					{
						if (const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
							Owner && !Owner->bShutdown && Owner->BindingGeneration == BindingEpoch)
						{
							Owner->Refresh();
						}
					});
				});
			StartedHandle = NewManager->OnSessionRecordingStarted().AddLambda(
				[WeakOwner, BindingEpoch](const TSharedPtr<FSessionInfo>& Session)
				{
					const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
					if (!Owner || Owner->bShutdown)
					{
						return;
					}

					const uint64 ClientEpoch = Owner->Client.GetGeneration();
					const TWeakPtr<FSessionInfo> WeakSession = Session;
					AsyncTask(ENamedThreads::GameThread, [WeakOwner, WeakSession, BindingEpoch, ClientEpoch]()
					{
						if (const TSharedPtr<FRecordingTransport> Current = WeakOwner.Pin())
						{
							Current->RecordingChanged(WeakSession, BindingEpoch, ClientEpoch, true);
						}
					});
				});
			StoppedHandle = NewManager->OnSessionRecordingStopped().AddLambda(
				[WeakOwner, BindingEpoch](const TSharedPtr<FSessionInfo>& Session)
				{
					const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
					if (!Owner || Owner->bShutdown)
					{
						return;
					}

					const uint64 ClientEpoch = Owner->Client.GetGeneration();
					const TWeakPtr<FSessionInfo> WeakSession = Session;
					AsyncTask(ENamedThreads::GameThread, [WeakOwner, WeakSession, BindingEpoch, ClientEpoch]()
					{
						if (const TSharedPtr<FRecordingTransport> Current = WeakOwner.Pin())
						{
							Current->RecordingChanged(WeakSession, BindingEpoch, ClientEpoch, false);
						}
					});
				});
			ExpiredHandle = NewManager->OnSessionExpired().AddLambda(
				[WeakOwner, BindingEpoch](const TSharedPtr<FSessionInfo>& Session)
				{
					const TWeakPtr<FSessionInfo> WeakSession = Session;
					AsyncTask(ENamedThreads::GameThread, [WeakOwner, WeakSession, BindingEpoch]()
					{
						const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
						const TSharedPtr<FSessionInfo> Expired = WeakSession.Pin();
						if (Owner && !Owner->bShutdown && Owner->BindingGeneration == BindingEpoch
							&& Expired && Expired == Owner->Selection.Pin())
						{
							Owner->bSelectionExpired = true;
							Owner->SelectTarget(FGuid());
						}
					});
				});
		}

		void RecordingChanged(const TWeakPtr<FSessionInfo>& WeakSession,
			uint64 BindingEpoch, uint64 ClientEpoch, bool bStarted)
		{
			if (bShutdown || BindingGeneration != BindingEpoch)
			{
				return;
			}

			Refresh();
			Observe(IRewindDebugger::Instance());
			const TSharedPtr<FSessionInfo> Session = WeakSession.Pin();
			if (Session && Session == Selection.Pin() && !bSelectionExpired
				&& Client.GetGeneration() == ClientEpoch)
			{
				Client.Query(bStarted);
			}

			RefreshSchedule();
		}

		void Refresh(bool bForce = false)
		{
			FNavigationRewindCallbackScope CallbackScope(
				FNavigationRewindCallbackScope::ECallback::ControllerRefresh);
			if (bShutdown)
			{
				return;
			}

			const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
			Client.SetRecordingLimits(FMath::Clamp(Settings->PolygonWindowTiles, 1, 63),
				FMath::RoundToInt32(FMath::Clamp(Settings->PolygonBandwidthKB, 1., 16384.) * 1024.));

			TSharedPtr<FRemoteSessionsManager> CurrentManager;
#if WITH_TRACE_BASED_DEBUGGERS
			if (UE::RewindDebugger::FRewindDebuggerEngineEditorBridge::IsInstantiated())
			{
				CurrentManager = UE::RewindDebugger::FRewindDebuggerEngineEditorBridge::Get()
					.GetSessionsManager();
			}
#endif
			if (Manager.Pin() != CurrentManager || bHadManager != CurrentManager.IsValid())
			{
				BindManager(CurrentManager);
				bForce = true;
			}

			TSharedPtr<IMessageBus> CurrentBus = CurrentManager ?
				CurrentManager->GetMessageBusInstance().Pin() : nullptr;
			const TSharedPtr<FMessageEndpoint> CurrentEndpoint = CurrentManager ?
				CurrentManager->GetMessageBusEndPoint().Pin() : nullptr;
			if (!CurrentBus)
			{
				CurrentBus = IMessagingModule::Get().GetDefaultBus();
			}

			if (!bForce && Bus.Pin() == CurrentBus && ManagerEndpoint.Pin() == CurrentEndpoint
				&& bHadBus == CurrentBus.IsValid()
				&& bHadManagerEndpoint == CurrentEndpoint.IsValid())
			{
				return;
			}

			ResetEndpoint();
			Bus = CurrentBus;
			ManagerEndpoint = CurrentEndpoint;
			bHadBus = CurrentBus.IsValid();
			bHadManagerEndpoint = CurrentEndpoint.IsValid();
			if (CurrentBus)
			{
				const TWeakPtr<FRecordingTransport> WeakOwner = AsShared();
				const uint64 EndpointEpoch = EndpointGeneration;
				Endpoint = FMessageEndpointBuilder("NavigationPolygonStatus", CurrentBus.ToSharedRef())
					.ReceivingOnThread(ENamedThreads::GameThread)
					.Handling<FNavigationPolygonRecordingStatusMessage>(
						[WeakOwner, EndpointEpoch](const FNavigationPolygonRecordingStatusMessage& Message,
							const TSharedRef<IMessageContext>&)
						{
							FNavigationRewindCallbackScope CallbackScope(
								FNavigationRewindCallbackScope::ECallback::ControllerStatus);
							AsyncTask(ENamedThreads::GameThread, [WeakOwner, EndpointEpoch, Message]()
							{
								const TSharedPtr<FRecordingTransport> Owner = WeakOwner.Pin();
								if (!Owner || Owner->bShutdown)
								{
									return;
								}

								Owner->Refresh();
								Owner->Observe(IRewindDebugger::Instance());
								if (Owner->EndpointGeneration == EndpointEpoch)
								{
									Owner->Receive(Message, Owner->Client.GetGeneration());
								}

								Owner->RefreshSchedule();
							});
						});
				if (Endpoint)
				{
					Endpoint->Subscribe<FNavigationPolygonRecordingStatusMessage>();
				}
			}

			Client.TransportChanged(bLocalTarget || Endpoint.IsValid());
			RefreshSchedule();
		}

		void Observe(IRewindDebugger* Debugger)
		{
			// The host exposes selection through a getter; analysis, tab, and control actions observe it before use.
			const TSharedPtr<FSessionInfo> Selected = Debugger ?
				Debugger->GetSelectedDebugSessionInfo() : nullptr;
			if (Selection.Pin() != Selected)
			{
				Selection = Selected;
				bSelectionExpired = false;
				SelectTarget(FGuid());
				Refresh();
			}

			bool bConcrete = Selected && !EnumHasAnyFlags(Selected->GetSessionTypeAttributes(),
				UE::TraceBasedDebuggers::ERemoteSessionAttributes::IsMultiSessionWrapper)
				&& !bSelectionExpired;
			const TSharedPtr<FRemoteSessionsManager> PinnedManager = Manager.Pin();
			if (bConcrete && PinnedManager && Selected->InstanceId != FApp::GetInstanceId())
			{
				const TSharedPtr<FSessionInfo> Active =
					PinnedManager->GetSessionInfo(Selected->InstanceId).Pin();
				bConcrete = Active == Selected;
			}

			const bool bNewLocalTarget = bConcrete && Selected->InstanceId == FApp::GetInstanceId();
			if (bLocalTarget != bNewLocalTarget)
			{
				SelectTarget(FGuid());
				bLocalTarget = bNewLocalTarget;
				Client.TransportChanged(bLocalTarget || Endpoint.IsValid());
			}

			SelectTarget(bConcrete ? Selected->InstanceId : FGuid());
		}

		void SelectTarget(FGuid InstanceId)
		{
			if (Client.GetStatus().InstanceId != InstanceId)
			{
				ViewpointSender.Release();
			}
			Client.Select(InstanceId);
			RefreshSchedule();
		}

		void Receive(const FNavigationPolygonRecordingStatusMessage& Message, uint64 Generation)
		{
			Client.Receive(Message, Generation);
			RefreshSchedule();
		}

		bool SetDesired(bool bEnabled)
		{
			const bool bAccepted = Client.SetDesired(bEnabled);
			RefreshSchedule();

			return bAccepted;
		}

		bool NeedsTicker() const
		{
			const FNavigationPolygonControlStatus& Status = Client.GetStatus();

			return !bShutdown && (Status.bPending || Status.State == ENavigationPolygonControlState::On);
		}

		void RefreshSchedule()
		{
			if (Client.GetStatus().State != ENavigationPolygonControlState::On)
			{
				ViewpointSender.Release();
			}
			if (!NeedsTicker())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
				TickHandle.Reset();
			}
			else if (!TickHandle.IsValid())
			{
				TickHandle = FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateSP(AsShared(), &FRecordingTransport::Tick),
					static_cast<float>(FNavigationCameraViewpointSender::ControllerTickInterval));
			}
		}

		bool Tick(float)
		{
			FNavigationRewindCallbackScope CallbackScope(
				FNavigationRewindCallbackScope::ECallback::ControllerTick);
			// Manager replacement and camera movement expose getters, sampled only during requests or active recording.
			Observe(IRewindDebugger::Instance());
			Refresh();
			Client.Tick();
			const FNavigationPolygonControlStatus& Status = Client.GetStatus();
			TOptional<FVector> CameraLocation;
			if (Status.State == ENavigationPolygonControlState::On && GCurrentLevelEditingViewportClient)
			{
				bool bPlayViewportActive = false;
				FLevelEditorModule* const Module =
					FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
				const TSharedPtr<ILevelEditor> LevelEditor = Module ? Module->GetFirstLevelEditor() : nullptr;
				if (LevelEditor)
				{
					for (const TSharedPtr<SLevelViewport>& Viewport : LevelEditor->GetViewports())
					{
						if (Viewport && &Viewport->GetLevelViewportClient() == GCurrentLevelEditingViewportClient)
						{
							bPlayViewportActive = Viewport->IsPlayInEditorViewportActive();
							break;
						}
					}
				}

				if (FNavigationRecordingControl::ShouldRecordEditorCamera(
					bPlayViewportActive, GEditor && GEditor->bIsSimulatingInEditor))
				{
					CameraLocation = GCurrentLevelEditingViewportClient->GetViewLocation();
				}
			}

			ViewpointSender.Tick(FPlatformTime::Seconds(),
				FNavigationRecordingControl::GetCameraViewpointInterval(), Status, CameraLocation);
			RefreshSchedule();

			return TickHandle.IsValid();
		}

		void Stop()
		{
			ViewpointSender.Release();
			bShutdown = true;
			RefreshSchedule();
			Client.Shutdown();
			UE::NavigationInsights::OnLocalPolygonRecordingStatus().Remove(LocalStatusHandle);
			LocalStatusHandle.Reset();
			IMessagingModule& Messaging = IMessagingModule::Get();
			Messaging.OnMessageBusStartup().Remove(BusStartupHandle);
			Messaging.OnMessageBusShutdown().Remove(BusShutdownHandle);
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			RemoveManager();
			ResetEndpoint();
			Selection.Reset();
		}

		FNavigationPolygonControlClient Client;
		FNavigationCameraViewpointSender ViewpointSender;
		TWeakPtr<FSessionInfo> Selection;
		TWeakPtr<FRemoteSessionsManager> Manager;
		TWeakPtr<IMessageBus> Bus;
		TWeakPtr<FMessageEndpoint> ManagerEndpoint;
		TSharedPtr<FMessageEndpoint> Endpoint;
		FDelegateHandle MessagingHandle;
		FDelegateHandle StartedHandle;
		FDelegateHandle StoppedHandle;
		FDelegateHandle ExpiredHandle;
		FDelegateHandle LocalStatusHandle;
		FDelegateHandle BusStartupHandle;
		FDelegateHandle BusShutdownHandle;
		FDelegateHandle ModulesChangedHandle;
		FTSTicker::FDelegateHandle TickHandle;
		uint64 EndpointGeneration = 0;
		uint64 BindingGeneration = 0;
		bool bSelectionExpired = false;
		bool bHadManager = false;
		bool bHadBus = false;
		bool bHadManagerEndpoint = false;
		bool bLocalTarget = false;
		bool bShutdown = false;
	};

	static TSharedPtr<FRecordingTransport> Transport;
	static float GCameraViewpointInterval = 2.f;
	static FAutoConsoleVariableRef CVarCameraViewpointInterval(
		TEXT("NavigationRewind.CameraViewpointInterval"), GCameraViewpointInterval,
		TEXT("Seconds between level editor camera locations sent as a polygon recording viewpoint while polygons record (0 disables, up to 10)."),
		ECVF_Default);

}

bool FNavigationRecordingControl::ShouldRecordEditorCamera(bool bPlayViewportActive, bool bSimulating)
{
	return !bPlayViewportActive || bSimulating;
}

void FNavigationRecordingControl::Initialize()
{
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::ControllerInitialize);
	using namespace UE::Navigation::Rewind;
	if (!Transport)
	{
		Transport = MakeShared<FRecordingTransport>();
		Transport->InitializeLocal();
		Transport->Refresh();
		Transport->Observe(IRewindDebugger::Instance());
	}
}

void FNavigationRecordingControl::Shutdown()
{
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::ControllerShutdown);
	using namespace UE::Navigation::Rewind;
	if (Transport)
	{
		Transport->Stop();
		Transport.Reset();
	}
}

void FNavigationRecordingControl::ObserveSelection(IRewindDebugger* Debugger)
{
	using namespace UE::Navigation::Rewind;
	if (Transport)
	{
		Transport->Observe(Debugger);
	}
}

bool FNavigationRecordingControl::SetPolygonsEnabled(bool bEnabled)
{
	using namespace UE::Navigation::Rewind;
	if (!Transport)
	{
		return false;
	}

	Transport->Observe(IRewindDebugger::Instance());
	Transport->Refresh();
	const bool bAccepted = Transport->SetDesired(bEnabled);
	UE_LOGF(LogNavigationRecording, Display,
		"NavigationPolygons requested=%d accepted=%d", bEnabled, bAccepted);

	return bAccepted;
}

FNavigationPolygonControlStatus FNavigationRecordingControl::GetStatus()
{
	using namespace UE::Navigation::Rewind;
	if (Transport)
	{
		Transport->Observe(IRewindDebugger::Instance());

		return Transport->Client.GetStatus();
	}

	return FNavigationPolygonControlStatus();
}

FText FNavigationRecordingControl::GetPolygonsRecordingTooltip()
{
	return NSLOCTEXT("NavigationRewindDetails", "RecordTip", "Pathfinds are recorded wherever they happen. Polygons are recorded only inside the squares around players and your editor camera. Off: only tile states, rebuild times and dirty areas are recorded, which costs less. The area size and bandwidth limit are in Editor Preferences > Plugins > Navigation Insights.");
}

double FNavigationRecordingControl::GetCameraViewpointInterval()
{
	// The cap keeps LifetimeIntervals intervals below the runtime's maximum viewpoint lifetime.
	return FMath::Clamp(static_cast<double>(UE::Navigation::Rewind::GCameraViewpointInterval), 0., 10.);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationRecordingControlLifetimeTests.inl"
#endif
