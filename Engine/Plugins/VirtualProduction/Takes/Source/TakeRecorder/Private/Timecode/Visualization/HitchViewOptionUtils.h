// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Templates/SharedPointerFwd.h"

class ISequencer;
class FExtender;

namespace UE::TakeRecorder
{
class FHitchViewModel_AnalyzedData;
	
/**
 * Builds an extender for the Sequencer view options adding:
 * - Show Frame Drop Markers
 * - Show Catchup Ranges
 * - Clear Recording Integrity Markers and Ranges 
 */
TSharedRef<FExtender> ExtendSequencerViewOptionsWithHitchVisualization();

void ExtendSequencerTimeSliderContextMenu();

/** Handles the FTakeRecorderCommands::Get().ClearRecordingIntegrityData. */
void Execute_ClearRecordingIntegrityData(TWeakPtr<ISequencer> InSequencer);
/** Whether FTakeRecorderCommands::Get().ClearRecordingIntegrityData can be executed, i.e. movie scene is not read-only. */
bool CanExecute_ClearRecordingIntegrityData(TWeakPtr<ISequencer> InSequencer);
}

#endif