// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "UObject/NameTypes.h"

namespace UE::AssetAccessRestrictions
{
	/**
	 * Returns whether MountPoint may reference Epic Internal assets.
	 * @note MountPoint is the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	UE_INTERNAL extern COREUOBJECT_API TDelegate<bool(FName /*MountPoint*/)> IsMountPointAllowedToReferenceEpicInternalAssets;

	/**
	 * Bindable override determining whether MountPoint may directly reference Private (PKG_NotExternallyReferenceable) assets in ReferencedMountPoint.
	 * Query through IsMountPointAllowedToReferencePrivateAssetsFrom() rather than this delegate directly, so the same-mount-point default applies when nothing is bound.
	 * @note This may be called during async loading, so any callback must be thread-safe and fast.
	 * @note MountPoint and ReferencedMountPoint are the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	UE_INTERNAL extern COREUOBJECT_API TDelegate<bool(FName /*MountPoint*/, FName /*ReferencedMountPoint*/)> IsMountPointAllowedToReferencePrivateAssetsFromOverride;

	/**
	 * Returns whether MountPoint may directly reference Private assets in ReferencedMountPoint. MountPoint == ReferencedMountPoint is always allowed.
	 * @note MountPoint and ReferencedMountPoint are the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	COREUOBJECT_API bool IsMountPointAllowedToReferencePrivateAssetsFrom(FName MountPoint, FName ReferencedMountPoint);
}
