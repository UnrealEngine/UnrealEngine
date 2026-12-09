// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerSubsystem.h"

#include "IInputDebugSession.h"
#include "PlayerInputDebuggerModel.h"
#include "PlayerInputReplayConversion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayerInputDebuggerSubsystem)

void UPlayerInputDebuggerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// TryGet rather than Get: creating the model starts discovery traffic, which
	// should not happen for every editor session that never opens the debugger.
	if (FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet())
	{
		BindModel(*Model);
	}
	ModelCreatedHandle = FPlayerInputDebuggerModel::OnModelCreated().AddUObject(this, &UPlayerInputDebuggerSubsystem::BindModel);
}

void UPlayerInputDebuggerSubsystem::Deinitialize()
{
	FPlayerInputDebuggerModel::OnModelCreated().Remove(ModelCreatedHandle);
	ModelCreatedHandle.Reset();
	UnbindModel();

	Super::Deinitialize();
}

void UPlayerInputDebuggerSubsystem::BindModel(FPlayerInputDebuggerModel& Model)
{
	UnbindModel();

	Model.OnInstancesChanged().AddWeakLambda(this, [this]()
	{
		OnInstancesChanged.Broadcast();
	});
	Model.OnSessionChanged().AddUObject(this, &UPlayerInputDebuggerSubsystem::HandleSessionChanged);
	Model.OnSessionStateChanged().AddUObject(this, &UPlayerInputDebuggerSubsystem::HandleSessionStateChanged);
	Model.OnPlayerControllersChanged().AddWeakLambda(this, [this]()
	{
		OnPlayerControllersChanged.Broadcast();
	});
	Model.OnEventLogAppended().AddUObject(this, &UPlayerInputDebuggerSubsystem::HandleEventLogAppended);
	Model.OnEventLogCleared().AddWeakLambda(this, [this]()
	{
		OnEventLogCleared.Broadcast();
	});

	BindSession();

	// Start from the current state so later changes compare against it.
	const TSharedPtr<IInputDebugSession> Session = BoundSession.Pin();
	LastReportedSessionState = Session
		? static_cast<EPlayerInputDebuggerSessionState>(Session->GetState())
		: EPlayerInputDebuggerSessionState::Disconnected;
}

void UPlayerInputDebuggerSubsystem::UnbindModel()
{
	UnbindSession();

	// The model may already be gone when its module shut down first; its
	// delegates died with it.
	if (FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet())
	{
		Model->OnInstancesChanged().RemoveAll(this);
		Model->OnSessionChanged().RemoveAll(this);
		Model->OnSessionStateChanged().RemoveAll(this);
		Model->OnPlayerControllersChanged().RemoveAll(this);
		Model->OnEventLogAppended().RemoveAll(this);
		Model->OnEventLogCleared().RemoveAll(this);
	}
}

void UPlayerInputDebuggerSubsystem::BindSession()
{
	UnbindSession();

	const FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet();
	const TSharedPtr<IInputDebugSession> Session = Model ? Model->GetSession() : nullptr;
	if (!Session)
	{
		return;
	}

	BoundSession = Session;
	Session->OnGlobalInfoChanged().AddWeakLambda(this, [this]()
	{
		OnGlobalInfoChanged.Broadcast();
	});
	Session->OnDevicesChanged().AddWeakLambda(this, [this]()
	{
		OnDevicesChanged.Broadcast();
	});
	Session->OnEnhancedInputChanged().AddWeakLambda(this, [this]()
	{
		OnEnhancedInputChanged.Broadcast();
	});
	Session->OnReplayStatusChanged().AddUObject(this, &UPlayerInputDebuggerSubsystem::HandleReplayStatusChanged);
	Session->OnEnhancedInputCommandResponse().AddWeakLambda(this, [this](const FPlayerInputDebuggerEnhancedInputCommandResponse& Response)
	{
		OnEnhancedInputCommandResponse.Broadcast(Response);
	});
}

void UPlayerInputDebuggerSubsystem::UnbindSession()
{
	if (const TSharedPtr<IInputDebugSession> Session = BoundSession.Pin())
	{
		Session->OnGlobalInfoChanged().RemoveAll(this);
		Session->OnDevicesChanged().RemoveAll(this);
		Session->OnEnhancedInputChanged().RemoveAll(this);
		Session->OnReplayStatusChanged().RemoveAll(this);
		Session->OnEnhancedInputCommandResponse().RemoveAll(this);
	}
	BoundSession.Reset();
}

void UPlayerInputDebuggerSubsystem::HandleSessionChanged()
{
	BindSession();
	OnSessionChanged.Broadcast();

	// The model detaches from a session before disconnecting it, so a dropped or
	// replaced session never reports its own Disconnected; report the new state here.
	HandleSessionStateChanged();
}

void UPlayerInputDebuggerSubsystem::HandleSessionStateChanged()
{
	const TSharedPtr<IInputDebugSession> Session = BoundSession.Pin();
	const EPlayerInputDebuggerSessionState State = Session
		? static_cast<EPlayerInputDebuggerSessionState>(Session->GetState())
		: EPlayerInputDebuggerSessionState::Disconnected;
	if (State == LastReportedSessionState)
	{
		return;
	}
	LastReportedSessionState = State;
	OnSessionStateChanged.Broadcast(State);
}

void UPlayerInputDebuggerSubsystem::HandleEventLogAppended(TArrayView<const TSharedPtr<const FInputDebugEventRecord>> Records)
{
	// Copying records into a UStruct array is only worth it when someone listens;
	// the event log can see thousands of records per second.
	if (!OnEventRecords.IsBound())
	{
		return;
	}

	TArray<FInputDebugEventRecord> Copies;
	Copies.Reserve(Records.Num());
	for (const TSharedPtr<const FInputDebugEventRecord>& Record : Records)
	{
		Copies.Add(*Record);
	}
	OnEventRecords.Broadcast(Copies);
}

void UPlayerInputDebuggerSubsystem::HandleReplayStatusChanged()
{
	if (OnReplayStatusChanged.IsBound())
	{
		if (const TSharedPtr<IInputDebugSession> Session = BoundSession.Pin())
		{
			OnReplayStatusChanged.Broadcast(UE::PlayerInputDebugger::Scripting::ToScriptReplayStatus(Session->GetReplayStatus()));
		}
	}
}
