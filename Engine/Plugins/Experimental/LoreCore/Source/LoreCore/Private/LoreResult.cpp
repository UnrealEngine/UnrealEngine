// Copyright Epic Games, Inc. All Rights Reserved.

#include "LoreResult.h"

bool FLoreResult::IsSuccess() const
{
	// A zero status is only half of it. COMPLETE can report success and the stream still be cut
	// short so the check has to live here to hold in every configuration.
	return StatusCode == 0 && bEndEventDelivered;
}
