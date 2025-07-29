// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UClass;
class UEngineCustomTimeStep;

namespace UE::TakeRecorder
{
/** Shows a notification that the current timestep is incompatible. */
void ShowIncompatibleTimestepNotification(UEngineCustomTimeStep* InTimestep);
	
/**
 * Shows a dialogue that ask the user to select a custom timestep.
 * @return The allocated timestep but not yet registered with the engine. 
 */
UEngineCustomTimeStep* AskUserToCreateFallbackTimestep();
}
