// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "SwitchboardTypes.h"

#include "SwitchboardEditorSubsystem.generated.h"

#define UE_API SWITCHBOARDEDITOR_API

/**
 * Script API for the Switchboard toolbar: starts Switchboard and SwitchboardListener and creates Switchboard configs,
 * without dialogs. Switchboard runs in the Python virtual environment of
 * unreal.SwitchboardEditorSettings.virtual_environment_path; install it once from the Switchboard toolbar menu.
 * Switchboard keeps running after the editor exits, and can only be closed from its own window.
 * Failures raise (RuntimeError in Python).
 */
UCLASS(MinimalAPI)
class USwitchboardEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Starts Switchboard with Arguments (e.g. "--config <path>"). Raises if Switchboard isn't installed (run its installer
	 *  from the Switchboard toolbar first) or it fails to start. Checking the installation can take a few seconds the
	 *  first time, or after virtual_environment_path changes. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void LaunchSwitchboard(const FString& Arguments = TEXT(""));

	/** Starts this engine's SwitchboardListener (Development build) with the listener arguments of
	 *  unreal.SwitchboardEditorSettings. Raises if SwitchboardListener hasn't been compiled or fails to start. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void LaunchSwitchboardListener();

	/** Whether a Switchboard process of the configured virtual environment is running on this machine. On Linux this
	 *  matches any process of that Python interpreter. */
	UFUNCTION(meta = (PythonCallable))
	UE_API bool IsSwitchboardRunning();

	/** Whether a SwitchboardListener process is running on this machine. */
	UFUNCTION(meta = (PythonCallable))
	UE_API bool IsSwitchboardListenerRunning();

	/** Starts Switchboard and has it write a new config for this project and the level open in the editor (the toolbar's
	 *  "Launch Switchboard with New Config" without the dialog). Options.dcra.dcra is the nDisplay stage the config's
	 *  nDisplay devices are made from; leave it unset for a config without nDisplay devices.
	 *  Raises if Switchboard isn't installed, NumEditorDevices is negative, the stage isn't a DisplayClusterRootActor or
	 *  its config asset isn't saved, or Switchboard fails to start. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void CreateSwitchboardConfig(const FSwitchboardNewConfigUserOptions& Options);
};

#undef UE_API
