// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerModel.h"

#include "IInputDebugSession.h"
#include "InputDebugInstanceDiscovery.h"
#include "Math/UnrealMathUtility.h"

namespace UE::PlayerInputDebugger::Private
{
	static TSharedPtr<FPlayerInputDebuggerModel> GModelInstance;
}

FPlayerInputDebuggerModel& FPlayerInputDebuggerModel::Get()
{
	using namespace UE::PlayerInputDebugger::Private;

	check(IsInGameThread());
	if (!GModelInstance.IsValid())
	{
		GModelInstance = MakeShared<FPlayerInputDebuggerModel>();
		// Discovery binds back through AsShared, which is only valid once the shared pointer owns the model.
		GModelInstance->Initialize();
		OnModelCreated().Broadcast(*GModelInstance);
	}
	return *GModelInstance;
}

FPlayerInputDebuggerModel::FOnModelCreated& FPlayerInputDebuggerModel::OnModelCreated()
{
	static FOnModelCreated Event;
	return Event;
}

FPlayerInputDebuggerModel* FPlayerInputDebuggerModel::TryGet()
{
	return UE::PlayerInputDebugger::Private::GModelInstance.Get();
}

void FPlayerInputDebuggerModel::Shutdown()
{
	using namespace UE::PlayerInputDebugger::Private;

	if (GModelInstance.IsValid())
	{
		GModelInstance->Disconnect();
		GModelInstance.Reset();
	}
}

FPlayerInputDebuggerModel::~FPlayerInputDebuggerModel()
{
	FTSTicker::RemoveTicker(ReleaseSessionsTickerHandle);

	if (Discovery.IsValid())
	{
		Discovery->Shutdown();
		Discovery.Reset();
	}
}

void FPlayerInputDebuggerModel::Initialize()
{
	Discovery = MakeShared<FInputDebugInstanceDiscovery>();
	Discovery->OnInstancesChanged().AddSP(this, &FPlayerInputDebuggerModel::HandleDiscoveredInstancesChanged);
	Discovery->Initialize();
}

const FPlayerInputDebuggerInstance* FPlayerInputDebuggerModel::FindInstance(const FGuid& InstanceId) const
{
	return Instances.FindByPredicate([&InstanceId](const FPlayerInputDebuggerInstance& Instance)
	{
		return Instance.Info.InstanceId == InstanceId;
	});
}

void FPlayerInputDebuggerModel::RefreshInstances()
{
	if (Discovery.IsValid())
	{
		Discovery->RefreshNow();
	}
}

void FPlayerInputDebuggerModel::AddStaticEndpoint(const FString& Endpoint)
{
	const FString Trimmed = Endpoint.TrimStartAndEnd();
	if (Discovery.IsValid() && !Trimmed.IsEmpty())
	{
		Discovery->AddStaticEndpointAsync(Trimmed);
	}
}

void FPlayerInputDebuggerModel::SetAutoConnectToLocalInstance(const bool bEnabled)
{
	bAutoConnectToLocalInstance = bEnabled;
	if (bEnabled)
	{
		bAutoConnectPaused = false;
	}
	TryAutoConnect();
}

void FPlayerInputDebuggerModel::AddAutoConnectRequest()
{
	++AutoConnectRequestCount;
	bAutoConnectPaused = false;
	TryAutoConnect();
}

void FPlayerInputDebuggerModel::RemoveAutoConnectRequest()
{
	ensure(AutoConnectRequestCount > 0);
	AutoConnectRequestCount = FMath::Max(AutoConnectRequestCount - 1, 0);
}

void FPlayerInputDebuggerModel::TryAutoConnect()
{
	if (IsAutoConnectToLocalInstanceEnabled() && !bAutoConnectPaused && !Session.IsValid())
	{
		ConnectToLocalInstanceInternal(/*bFromAutoConnect*/ true);
	}
}

void FPlayerInputDebuggerModel::HandleDiscoveredInstancesChanged()
{
	Instances.Reset();
	for (const FInputDebugInstanceDiscovery::FInstanceEntry& Entry : Discovery->GetInstances())
	{
		FPlayerInputDebuggerInstance& Instance = Instances.AddDefaulted_GetRef();
		Instance.Info = Entry.Info;
		Instance.ServiceAddress = Entry.ServiceAddress;
		Instance.bIsThisProcess = Entry.IsThisProcess();
	}

	InstancesChangedEvent.Broadcast();

	TryAutoConnect();
}

bool FPlayerInputDebuggerModel::ConnectToInstance(const FGuid& InstanceId)
{
	return ConnectToInstanceInternal(InstanceId, /*bFromAutoConnect*/ false);
}

bool FPlayerInputDebuggerModel::ConnectToInstanceInternal(const FGuid& InstanceId, const bool bFromAutoConnect)
{
	const FPlayerInputDebuggerInstance* Instance = FindInstance(InstanceId);
	if (Instance == nullptr)
	{
		return false;
	}

	// Copy before Disconnect: listeners of the disconnect may refresh discovery and reallocate Instances.
	const FPlayerInputDebuggerInstance Target = *Instance;

	DisconnectInternal();
	ClearEventLog();

	// Listeners of the disconnect/clear broadcasts can connect somewhere
	// themselves; that nested request is newer, so it wins.
	if (Session.IsValid())
	{
		return false;
	}

	const TSharedRef<IInputDebugSession> NewSession = UE::PlayerInputDebugger::CreateMessageBusSession(Target.Info, Target.ServiceAddress);
	Session = NewSession;
	ConnectedInstanceId = Target.Info.InstanceId;
	bSessionFromAutoConnect = bFromAutoConnect;
	TargetPlayerControllerId = INDEX_NONE;

	SessionStateChangedHandle = NewSession->OnStateChanged().AddSP(this, &FPlayerInputDebuggerModel::HandleSessionStateChanged);
	SessionPlayerControllersChangedHandle = NewSession->OnPlayerControllersChanged().AddSP(this, &FPlayerInputDebuggerModel::HandleSessionPlayerControllersChanged);
	SessionEventRecordsHandle = NewSession->OnEventRecords().AddSP(this, &FPlayerInputDebuggerModel::HandleSessionEventRecords);

	// Set before Connect so the subscribe request already carries the filter.
	NewSession->SetEventFilterFlags(EventFilterFlags);

	SessionChangedEvent.Broadcast();

	// A session-changed listener may have disconnected or replaced the session.
	if (Session != NewSession)
	{
		return false;
	}

	NewSession->Connect();
	return true;
}

bool FPlayerInputDebuggerModel::ConnectToLocalInstance()
{
	return ConnectToLocalInstanceInternal(/*bFromAutoConnect*/ false);
}

bool FPlayerInputDebuggerModel::ConnectToLocalInstanceInternal(const bool bFromAutoConnect)
{
	for (const FPlayerInputDebuggerInstance& Instance : Instances)
	{
		if (Instance.bIsThisProcess)
		{
			return ConnectToInstanceInternal(Instance.Info.InstanceId, bFromAutoConnect);
		}
	}
	return false;
}

void FPlayerInputDebuggerModel::Disconnect()
{
	bAutoConnectPaused = true;
	DisconnectInternal();
}

void FPlayerInputDebuggerModel::DisconnectInternal()
{
	if (!Session.IsValid())
	{
		return;
	}

	Session->OnStateChanged().Remove(SessionStateChangedHandle);
	Session->OnPlayerControllersChanged().Remove(SessionPlayerControllersChangedHandle);
	Session->OnEventRecords().Remove(SessionEventRecordsHandle);
	SessionStateChangedHandle.Reset();
	SessionPlayerControllersChangedHandle.Reset();
	SessionEventRecordsHandle.Reset();

	// Keep the session alive until listeners have detached from it.
	const TSharedPtr<IInputDebugSession> OldSession = MoveTemp(Session);
	ConnectedInstanceId.Invalidate();
	bSessionFromAutoConnect = false;
	TargetPlayerControllerId = INDEX_NONE;

	SessionChangedEvent.Broadcast();
	PlayerControllersChangedEvent.Broadcast();

	OldSession->Disconnect();

	// Disconnect may run inside one of OldSession's own broadcasts (a script
	// handler reacting to a session event), so it must outlive this call.
	ReleasedSessions.Add(OldSession);
	if (!ReleaseSessionsTickerHandle.IsValid())
	{
		ReleaseSessionsTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FPlayerInputDebuggerModel::ReleaseSessions));
	}
}

bool FPlayerInputDebuggerModel::ReleaseSessions(float DeltaTime)
{
	ReleaseSessionsTickerHandle.Reset();
	ReleasedSessions.Reset();
	return false;
}

void FPlayerInputDebuggerModel::HandleSessionStateChanged()
{
	SessionStateChangedEvent.Broadcast();
}

void FPlayerInputDebuggerModel::HandleSessionPlayerControllersChanged()
{
	// Keep the current target when it still exists; otherwise follow the first
	// local player controller, matching the capture service's default target.
	int32 NewTarget = INDEX_NONE;
	for (const FInputDebugPlayerControllerInfo& Info : Session->GetPlayerControllers())
	{
		if (TargetPlayerControllerId != INDEX_NONE && Info.PlayerControllerId == TargetPlayerControllerId)
		{
			NewTarget = Info.PlayerControllerId;
			break;
		}
		if (NewTarget == INDEX_NONE && Info.bIsLocalController)
		{
			NewTarget = Info.PlayerControllerId;
		}
	}

	TargetPlayerControllerId = NewTarget;
	Session->SetTargetPlayerController(TargetPlayerControllerId);

	PlayerControllersChangedEvent.Broadcast();
}

void FPlayerInputDebuggerModel::SetTargetPlayerController(const int32 PlayerControllerId)
{
	TargetPlayerControllerId = PlayerControllerId;
	if (Session.IsValid())
	{
		Session->SetTargetPlayerController(TargetPlayerControllerId);
	}
}

void FPlayerInputDebuggerModel::SetEventFilterFlags(const uint32 Flags)
{
	EventFilterFlags = Flags;
	if (Session.IsValid())
	{
		Session->SetEventFilterFlags(EventFilterFlags);
	}
}

void FPlayerInputDebuggerModel::HandleSessionEventRecords(const TArrayView<const FInputDebugEventRecord> Records)
{
	if (Records.IsEmpty())
	{
		return;
	}

	const int32 FirstNew = EventLog.Num();
	EventLog.Reserve(EventLog.Num() + Records.Num());
	for (const FInputDebugEventRecord& Record : Records)
	{
		EventLog.Add(MakeShared<FInputDebugEventRecord>(Record));
	}
	EventLogEndSequence += Records.Num();

	// Copy the new records out before trimming, which may shift or drop them.
	TArray<TSharedPtr<const FInputDebugEventRecord>> Appended(MakeArrayView(EventLog).RightChop(FirstNew));
	TrimEventLog();

	EventLogAppendedEvent.Broadcast(Appended);
}

void FPlayerInputDebuggerModel::TrimEventLog()
{
	const int32 Excess = EventLog.Num() - EventLogCapacity;
	if (Excess > 0)
	{
		EventLog.RemoveAt(0, Excess, EAllowShrinking::No);
	}
}

void FPlayerInputDebuggerModel::ClearEventLog()
{
	// EventLogEndSequence keeps counting so pollers never see sequences move backwards.
	EventLog.Reset();
	EventLogClearedEvent.Broadcast();
}

void FPlayerInputDebuggerModel::SetEventLogCapacity(const int32 Capacity)
{
	EventLogCapacity = FMath::Max(1, Capacity);
	TrimEventLog();
}
