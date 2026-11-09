// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardDataStores/SubsonicDataStoreBase.h"

namespace UE::Subsonic
{
	void USubsonicDataStoreBase::Initialize(FSubsystemCollectionBase& Collection)
	{
		Core::ISubsonicDataStoreInterface::Register();
	}

	void USubsonicDataStoreBase::Deinitialize()
	{
		Core::ISubsonicDataStoreInterface::Unregister();
	}
} // namespace UE::Subsonic