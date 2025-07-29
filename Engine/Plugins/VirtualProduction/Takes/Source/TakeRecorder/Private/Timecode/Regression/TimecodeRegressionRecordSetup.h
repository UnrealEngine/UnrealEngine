// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GuardTimecodeProvider.h"
#include "GuardTimestep.h"
#include "Estimation/TimecodeRegressionProvider.h"
#include "Misc/Optional.h"
#include "Recorder/TakeRecorder.h"
#include "Templates/UnrealTemplate.h"

namespace UE::TakeRecorder
{
/**
 * Sets up the UEngine::TimecodeProvider so timecode is not skipped when an engine frame takes longer than expected ("hitches").
 * This is root class is responsible for setting up this for this workflow and acts as a mediator for setting up relevant systems.
 */
class FTimecodeRegressionRecordSetup : public FNoncopyable
{
public:

	FTimecodeRegressionRecordSetup();
	~FTimecodeRegressionRecordSetup();

private:

	/** State to save for the duration of a recording. Cleans up engine state after recording. */
	struct FRecordOverrides
	{
		// Member order matters: UEngineCustomTimeStep::Initialize must be run first to give it a chance to set global FApp::CurrentTime. 
		
		/** Set if there was no custom timestep and the user chose one in the pop-up dialogue. */
		TOptional<FGuardTimestep> TimestepOverride;
		/** Set while the recording and if the user did not disable it. */
		FGuardTimecodeProvider TimecodeOverride;

		FRecordOverrides(UTimecodeProvider* InOverride) : TimecodeOverride(InOverride) {}
		FRecordOverrides(UEngineCustomTimeStep* InTimestep, UTimecodeRegressionProvider* InTimecode)
			: TimestepOverride(InPlace, InTimestep), TimecodeOverride(InTimecode) {}
	};
	/** Set while the recording and if the user did not disable this feature. */
	TOptional<FRecordOverrides> RecordData;
	
	/** Sets the hitchless systems once all global state is set up (specifically UTakeRecorderSubsystem) */
	void OnPostEngineInit();
	/** Deinits the systems; */
	void CleanUp();

	void OnInitializeRecording(UTakeRecorder* TakeRecorder) { SetupEngineEnvironmentForRecording(); }
	void OnFinishRecording(UTakeRecorder* TakeRecorder) { RecordData.Reset(); }
	void OnCancelRecording(UTakeRecorder* TakeRecorder) { RecordData.Reset(); }

	/** Sets up timecode and optionally the custom time step. */
	void SetupEngineEnvironmentForRecording();
};
}

