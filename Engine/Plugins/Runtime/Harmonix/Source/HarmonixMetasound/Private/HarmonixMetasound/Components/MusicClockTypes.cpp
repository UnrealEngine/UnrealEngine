// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "HarmonixMetasound/Components/WallClockMusicClockDriver.h"
#include "HarmonixMetasound/Components/MetasoundMusicClockDriver.h"

TSharedPtr<FMusicClockDriverBase> FWallClockMusicClockSettings::MakeInstance(UObject* WorldContextObj) const
{
	return MakeShared<FWallClockMusicClockDriver>(WorldContextObj, *this);
}

TSharedPtr<FMusicClockDriverBase> FMetasoundMusicClockSettings::MakeInstance(UObject* WorldContextObj) const
{
	return MakeShared<FMetasoundMusicClockDriver>(WorldContextObj, *this);
}