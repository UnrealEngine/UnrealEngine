// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointerFwd.h"

class ISequencerTrackFilters;

namespace UE::Sequencer
{
/** Opens a dialog for saving the current filter set as a custom text filter. */
void OpenDialog_SaveCurrentFilterSetAsCustomTextFilter(const TSharedRef<ISequencerTrackFilters>& InFilterBar);

/** Opens a dialog that helps the user for creating custom text expressions. */
void OpenDialog_TextExpressionHelp(const TSharedRef<ISequencerTrackFilters>& InFilterBar);
}

