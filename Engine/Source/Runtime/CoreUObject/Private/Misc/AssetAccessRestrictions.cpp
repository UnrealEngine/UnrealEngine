// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AssetAccessRestrictions.h"

TDelegate<bool(FName /*MountPoint*/)> UE::AssetAccessRestrictions::IsMountPointAllowedToReferenceEpicInternalAssets;
