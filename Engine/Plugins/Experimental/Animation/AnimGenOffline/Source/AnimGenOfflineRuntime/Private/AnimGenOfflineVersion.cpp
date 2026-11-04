// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineVersion.h"
#include "UObject/DevObjectVersion.h"

namespace UE::AnimGenOffline
{
	// Unique version ID.
	const FGuid FAnimGenOfflineVersion::GUID(0x90C51160, 0x9B3D43A5, 0x87147B48, 0x77C066B2);

	// Register the custom version.
	FDevVersionRegistration AnimGenOfflineVersionRegistration(FAnimGenOfflineVersion::GUID, FAnimGenOfflineVersion::LatestVersion,
		TEXT("Dev-AnimGenOffline"));
}
