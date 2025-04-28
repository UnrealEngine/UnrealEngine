// Copyright Epic Games, Inc. All Rights Reserved.

#include "MusicEnvironmentClockSource.h"

void IMusicEnvironmentClockSource::GetCurrentBarBeat(float& Bar, float& BeatInBar)
{
	FMusicalTime MusicalTime = GetPositionMusicalTime();
	Bar = MusicalTime.FractionalBar();
	BeatInBar = MusicalTime.FractionalBeatInBar();
}
