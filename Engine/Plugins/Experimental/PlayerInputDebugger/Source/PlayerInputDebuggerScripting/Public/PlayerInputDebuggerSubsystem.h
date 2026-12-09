// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorSubsystem.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerRecords.h"
#include "PlayerInputDebuggerScriptingTypes.h"
#include "Templates/SharedPointer.h"

#include "PlayerInputDebuggerSubsystem.generated.h"

#define UE_API PLAYERINPUTDEBUGGERSCRIPTING_API

class FPlayerInputDebuggerModel;
class IInputDebugSession;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnPlayerInputDebuggerChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPlayerInputDebuggerSessionStateChanged, EPlayerInputDebuggerSessionState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPlayerInputDebuggerEventRecords, const TArray<FInputDebugEventRecord>&, Records);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPlayerInputDebuggerReplayStatusChanged, const FPlayerInputDebuggerReplayStatus&, Status);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPlayerInputDebuggerEnhancedInputCommandResponse, const FPlayerInputDebuggerEnhancedInputCommandResponse&, Response);

/**
 * Push-style notifications from the Player Input Debugger for Python and editor
 * Blueprints. Everything here can also be polled through
 * UPlayerInputDebuggerLibrary; bind these to react without polling.
 *
 * Python:
 *   subsystem = unreal.get_editor_subsystem(unreal.PlayerInputDebuggerSubsystem)
 *   subsystem.on_event_records.add_callable(lambda records: ...)
 *
 * Binding does not start discovery on its own: the events start firing once the
 * debugger model exists, which is the first time the debugger tab opens or a
 * UPlayerInputDebuggerLibrary function is called.
 */
UCLASS(MinimalAPI)
class UPlayerInputDebuggerSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	/** The list returned by UPlayerInputDebuggerLibrary::GetInstances changed. */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnInstancesChanged;

	/** A session was created, replaced or dropped (connect / disconnect). */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnSessionChanged;

	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerSessionStateChanged OnSessionStateChanged;

	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnPlayerControllersChanged;

	/** Records just appended to the event log (after the capture-side filter). */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerEventRecords OnEventRecords;

	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnEventLogCleared;

	/** Focused widget, input mode, input component stack, CommonUI state. */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnGlobalInfoChanged;

	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnDevicesChanged;

	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerChanged OnEnhancedInputChanged;

	/** Replay state of the connected instance. */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerReplayStatusChanged OnReplayStatusChanged;

	/** The instance answered an Enhanced Input command sent through UPlayerInputDebuggerLibrary. */
	UPROPERTY(BlueprintAssignable, Category = "Player Input Debugger")
	FOnPlayerInputDebuggerEnhancedInputCommandResponse OnEnhancedInputCommandResponse;

private:
	void BindModel(FPlayerInputDebuggerModel& Model);
	void UnbindModel();
	void BindSession();
	void UnbindSession();

	void HandleSessionChanged();
	void HandleSessionStateChanged();
	void HandleEventLogAppended(TArrayView<const TSharedPtr<const FInputDebugEventRecord>> Records);
	void HandleReplayStatusChanged();

	FDelegateHandle ModelCreatedHandle;
	TWeakPtr<IInputDebugSession> BoundSession;
	EPlayerInputDebuggerSessionState LastReportedSessionState = EPlayerInputDebuggerSessionState::Disconnected;
};

#undef UE_API
