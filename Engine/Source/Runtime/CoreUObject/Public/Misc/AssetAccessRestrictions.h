// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"

namespace UE::AssetAccessRestrictions
{
	/**
	 * Returns whether MountPoint may reference Epic Internal assets.
	 * @note MountPoint is the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	extern COREUOBJECT_API TDelegate<bool(FName /*MountPoint*/)> IsMountPointAllowedToReferenceEpicInternalAssets;
}
