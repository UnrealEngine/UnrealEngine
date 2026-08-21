// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"

class UObject;

namespace PlaceholderUtils
{
	/**
	 * Returns whether any of the object's properties reference a placeholder, either directly or through the
	 * object's own nested subobjects
	 */
	bool HasPlaceholderReferences(TNotNull<UObject*> Object);
}
