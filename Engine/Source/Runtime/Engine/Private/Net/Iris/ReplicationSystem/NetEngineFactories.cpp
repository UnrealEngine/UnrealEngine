// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Iris/ReplicationSystem/NetEngineFactories.h"

#include "Net/Iris/ReplicationSystem/NetActorFactory.h"
#include "Net/Iris/ReplicationSystem/NetSubObjectFactory.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"

#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

namespace UE::Net
{

namespace Private
{
	static bool bAreFactoriesRegistered = false;
}

void InitEngineNetObjectFactories()
{
	using namespace UE::Net::Private;

	if (ensure(bAreFactoriesRegistered == false))
	{
		// Pinned: these register once from this single site at ObjectSystemReady, before any
		// plugin factory can, so they keep ids 0-2 when the table is canonicalized at lock.
		FNetObjectFactoryRegistry::RegisterFactory(UNetActorFactory::StaticClass(), UNetActorFactory::GetFactoryName(), ENetObjectFactoryOrder::Pinned);
		FNetObjectFactoryRegistry::RegisterFactory(UNetSubObjectFactory::StaticClass(), UNetSubObjectFactory::GetFactoryName(), ENetObjectFactoryOrder::Pinned);
		FNetObjectFactoryRegistry::RegisterFactory(UNetRootObjectFactory::StaticClass(), UNetRootObjectFactory::GetFactoryName(), ENetObjectFactoryOrder::Pinned);
		bAreFactoriesRegistered = true;
	}
}

void ShutdownEngineNetObjectFactories()
{
	using namespace UE::Net::Private;

	if (bAreFactoriesRegistered)
	{
		FNetObjectFactoryRegistry::UnregisterFactory(UNetActorFactory::GetFactoryName());
		FNetObjectFactoryRegistry::UnregisterFactory(UNetSubObjectFactory::GetFactoryName());
		FNetObjectFactoryRegistry::UnregisterFactory(UNetRootObjectFactory::GetFactoryName());
		bAreFactoriesRegistered = false;
	}
}

} // end namespace UE::Net
