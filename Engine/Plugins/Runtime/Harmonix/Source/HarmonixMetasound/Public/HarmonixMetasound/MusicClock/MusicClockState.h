// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "HarmonixMidi/MidiSongPos.h"

#include "MusicClockState.generated.h"

UENUM(BlueprintType)
enum class EMusicClockState : uint8
{
	Stopped,
	Paused,
	Running,
};

/** How a clock's position jumped, when it did not advance contiguously. */
UENUM(BlueprintType)
enum class EMusicTimeDiscontinuityType : uint8
{
	Loop,
	Seek,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMusicClockPlayStateEvent, EMusicClockState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMusicClockTimeDiscontinuityEvent, EMusicTimeDiscontinuityType, Type, const FMidiSongPos&, PreviousPos, const FMidiSongPos&, NewPos);
