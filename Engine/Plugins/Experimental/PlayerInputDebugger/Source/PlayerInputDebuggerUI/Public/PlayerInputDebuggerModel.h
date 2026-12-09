// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "IMessageContext.h"
#include "Misc/Guid.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerRecords.h"
#include "Templates/SharedPointer.h"

class FInputDebugInstanceDiscovery;
class IInputDebugSession;

/** A capture service instance found by discovery. */
struct FPlayerInputDebuggerInstance
{
	FPlayerInputDebuggerServicePong Info;
	FMessageAddress ServiceAddress;
	bool bIsThisProcess = false;
};

/**
 * Process-wide state of the Player Input Debugger: instance discovery, the
 * active session, the targeted player controller, the capture-side event
 * filter and the event log.
 *
 * SPlayerInputDebuggerPanel is a view of this model, and the scripting module
 * (Python / Blueprint) drives the same instance, so everything a user can see
 * or do in the debugger is reachable without the UI being open.
 *
 * Game thread only. Session data arrives through message bus handlers that run
 * on core ticks, so callers that connect or send commands must let frames pass
 * before reading results.
 */
class FPlayerInputDebuggerModel : public TSharedFromThis<FPlayerInputDebuggerModel>
{
public:
	/** Creates the model and starts discovery on first use. */
	static PLAYERINPUTDEBUGGERUI_API FPlayerInputDebuggerModel& Get();

	/** Null before first use and after Shutdown; for teardown paths that must not recreate the model. */
	static PLAYERINPUTDEBUGGERUI_API FPlayerInputDebuggerModel* TryGet();

	/** Disconnects and destroys the model; called at module shutdown. */
	static PLAYERINPUTDEBUGGERUI_API void Shutdown();

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnModelCreated, FPlayerInputDebuggerModel&);

	/**
	 * Fires once the model exists, so listeners can bind without being the ones
	 * who create it (creating it starts discovery traffic).
	 */
	static PLAYERINPUTDEBUGGERUI_API FOnModelCreated& OnModelCreated();

	PLAYERINPUTDEBUGGERUI_API ~FPlayerInputDebuggerModel();

	// Instances

	const TArray<FPlayerInputDebuggerInstance>& GetInstances() const
	{
		return Instances;
	}

	PLAYERINPUTDEBUGGERUI_API const FPlayerInputDebuggerInstance* FindInstance(const FGuid& InstanceId) const;

	/** Publishes a discovery ping now instead of waiting for the next periodic one. */
	PLAYERINPUTDEBUGGERUI_API void RefreshInstances();

	/**
	 * Registers a unicast "host:port" endpoint for devices multicast discovery
	 * cannot reach. Host names are resolved off the game thread; the instance
	 * shows up through OnInstancesChanged once it answers.
	 */
	PLAYERINPUTDEBUGGERUI_API void AddStaticEndpoint(const FString& Endpoint);

	/**
	 * When enabled, attaches to this process's capture service as soon as it is discovered and nothing else is connected.
	 * Enabling also resumes auto-connect after an explicit Disconnect().
	 */
	PLAYERINPUTDEBUGGERUI_API void SetAutoConnectToLocalInstance(bool bEnabled);

	/**
	 * Counted auto-connect for views (the debugger panel): auto-connect stays on
	 * while SetAutoConnectToLocalInstance(true) is in effect or any request is
	 * outstanding, so closing a view does not turn off a script's auto-connect.
	 * Adding a request also resumes auto-connect after an explicit Disconnect().
	 */
	PLAYERINPUTDEBUGGERUI_API void AddAutoConnectRequest();
	PLAYERINPUTDEBUGGERUI_API void RemoveAutoConnectRequest();

	bool IsAutoConnectToLocalInstanceEnabled() const
	{
		return bAutoConnectToLocalInstance || AutoConnectRequestCount > 0;
	}

	/** True when the current session was opened by auto-connect rather than an explicit connect call. */
	bool IsSessionFromAutoConnect() const
	{
		return bSessionFromAutoConnect;
	}

	// Session

	/** Replaces the current session with one attached to the given instance. Returns false if the instance is unknown. */
	PLAYERINPUTDEBUGGERUI_API bool ConnectToInstance(const FGuid& InstanceId);

	/** Connects to this process's capture service. Returns false if it has not been discovered yet. */
	PLAYERINPUTDEBUGGERUI_API bool ConnectToLocalInstance();

	/**
	 * Drops the session. The event log is kept so it can still be inspected or saved.
	 * Auto-connect is paused until it is enabled or requested again, so it neither
	 * undoes the disconnect nor clears the log by reconnecting.
	 */
	PLAYERINPUTDEBUGGERUI_API void Disconnect();

	const TSharedPtr<IInputDebugSession>& GetSession() const
	{
		return Session;
	}

	const FGuid& GetConnectedInstanceId() const
	{
		return ConnectedInstanceId;
	}

	// Player controller targeting

	/** Snapshots and Enhanced Input state follow this player controller; INDEX_NONE lets the capture side pick. */
	PLAYERINPUTDEBUGGERUI_API void SetTargetPlayerController(int32 PlayerControllerId);

	int32 GetTargetPlayerController() const
	{
		return TargetPlayerControllerId;
	}

	// Capture-side event filtering

	/** See UE::PlayerInputDebugger::EEventFilter. Persists across sessions. */
	PLAYERINPUTDEBUGGERUI_API void SetEventFilterFlags(uint32 Flags);

	uint32 GetEventFilterFlags() const
	{
		return EventFilterFlags;
	}

	// Event log

	/** Oldest first. Records are immutable once logged, so holding a pointer past a trim is safe. */
	const TArray<TSharedPtr<const FInputDebugEventRecord>>& GetEventLog() const
	{
		return EventLog;
	}

	/**
	 * Number of records ever appended; clearing does not reset it. The record at
	 * GetEventLog()[I] has sequence EndSequence - EventLog.Num() + I, which lets
	 * pollers fetch only what arrived since their last read.
	 */
	uint64 GetEventLogEndSequence() const
	{
		return EventLogEndSequence;
	}

	PLAYERINPUTDEBUGGERUI_API void ClearEventLog();

	/** Oldest records are dropped once the log exceeds this; clamped to at least 1. */
	PLAYERINPUTDEBUGGERUI_API void SetEventLogCapacity(int32 Capacity);

	int32 GetEventLogCapacity() const
	{
		return EventLogCapacity;
	}

	// Events

	DECLARE_MULTICAST_DELEGATE(FOnModelChanged);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEventLogAppended, TArrayView<const TSharedPtr<const FInputDebugEventRecord>>);

	FOnModelChanged& OnInstancesChanged()
	{
		return InstancesChangedEvent;
	}

	/** The session was created, replaced or dropped. */
	FOnModelChanged& OnSessionChanged()
	{
		return SessionChangedEvent;
	}

	/** Forwarded from the active session's state changes. */
	FOnModelChanged& OnSessionStateChanged()
	{
		return SessionStateChangedEvent;
	}

	/** Fires after the model has re-resolved the target player controller against the new list. */
	FOnModelChanged& OnPlayerControllersChanged()
	{
		return PlayerControllersChangedEvent;
	}

	/** Records appended by the last batch. The log is trimmed after appending, so a batch larger than the capacity is not all still in the log. */
	FOnEventLogAppended& OnEventLogAppended()
	{
		return EventLogAppendedEvent;
	}

	FOnModelChanged& OnEventLogCleared()
	{
		return EventLogClearedEvent;
	}

private:
	void Initialize();
	void TryAutoConnect();
	void DisconnectInternal();
	bool ConnectToInstanceInternal(const FGuid& InstanceId, bool bFromAutoConnect);
	bool ConnectToLocalInstanceInternal(bool bFromAutoConnect);
	void HandleDiscoveredInstancesChanged();
	void HandleSessionStateChanged();
	void HandleSessionPlayerControllersChanged();
	void HandleSessionEventRecords(TArrayView<const FInputDebugEventRecord> Records);
	void TrimEventLog();
	bool ReleaseSessions(float DeltaTime);

	TSharedPtr<FInputDebugInstanceDiscovery> Discovery;
	TArray<FPlayerInputDebuggerInstance> Instances;
	bool bAutoConnectToLocalInstance = false;
	int32 AutoConnectRequestCount = 0;
	/** Set by an explicit Disconnect(); auto-connect stays off until re-enabled or re-requested. */
	bool bAutoConnectPaused = false;
	bool bSessionFromAutoConnect = false;

	TSharedPtr<IInputDebugSession> Session;
	FGuid ConnectedInstanceId;
	FDelegateHandle SessionStateChangedHandle;
	FDelegateHandle SessionPlayerControllersChangedHandle;
	FDelegateHandle SessionEventRecordsHandle;

	/** Disconnected sessions, kept alive until the next core tick. */
	TArray<TSharedPtr<IInputDebugSession>> ReleasedSessions;
	FTSTicker::FDelegateHandle ReleaseSessionsTickerHandle;

	int32 TargetPlayerControllerId = INDEX_NONE;
	uint32 EventFilterFlags = 0;

	TArray<TSharedPtr<const FInputDebugEventRecord>> EventLog;
	uint64 EventLogEndSequence = 0;
	int32 EventLogCapacity = 1024;

	FOnModelChanged InstancesChangedEvent;
	FOnModelChanged SessionChangedEvent;
	FOnModelChanged SessionStateChangedEvent;
	FOnModelChanged PlayerControllersChangedEvent;
	FOnEventLogAppended EventLogAppendedEvent;
	FOnModelChanged EventLogClearedEvent;
};
