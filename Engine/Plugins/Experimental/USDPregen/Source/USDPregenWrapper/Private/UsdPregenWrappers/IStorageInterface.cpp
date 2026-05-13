// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/IStorageInterface.h"

#include "UsdPregenWrappers/ManifestTypes.h"

namespace UE::UsdPregen
{
	IStorageInterface::~IStorageInterface() = default;

	FManifestSaveResult IStorageInterface::PersistManifestPayload(const FTargetUid& TargetUid)
	{
		return {};
	}
}	 // namespace UE::UsdPregen
