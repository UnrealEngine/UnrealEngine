// Copyright Epic Games, Inc. All Rights Reserved.

#include "Filters/SequencerFilterAreaConfig.h"

void FSequencerFilterAreaConfig::SetIsFilterBarVisible(bool bNewIsVisible)
{
	bIsFilterBarVisible = bNewIsVisible;
}

bool FSequencerFilterAreaConfig::IsFilterBarVisible() const
{
	return bIsFilterBarVisible;
}
