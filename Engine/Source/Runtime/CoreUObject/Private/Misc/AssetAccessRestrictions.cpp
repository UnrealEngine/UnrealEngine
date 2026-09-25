// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AssetAccessRestrictions.h"

TDelegate<bool(FName /*MountPoint*/)> UE::AssetAccessRestrictions::IsMountPointAllowedToReferenceEpicInternalAssets;

TDelegate<bool(FName, FName)> UE::AssetAccessRestrictions::IsMountPointAllowedToReferencePrivateAssetsFromOverride;

bool UE::AssetAccessRestrictions::IsMountPointAllowedToReferencePrivateAssetsFrom(FName MountPoint, FName ReferencedMountPoint)
{
	// Identical mount points MUST allow direct references, so the override isn't allowed to prevent this
	if (MountPoint == ReferencedMountPoint)
	{
		return true;
	}

	if (IsMountPointAllowedToReferencePrivateAssetsFromOverride.IsBound())
	{
		return IsMountPointAllowedToReferencePrivateAssetsFromOverride.Execute(MountPoint, ReferencedMountPoint);
	}

	return false;
}
