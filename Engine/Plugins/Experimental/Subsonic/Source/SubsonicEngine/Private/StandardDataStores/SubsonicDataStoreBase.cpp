// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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