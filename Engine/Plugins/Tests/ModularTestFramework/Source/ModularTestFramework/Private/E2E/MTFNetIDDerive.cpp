// Copyright Epic Games, Inc. All Rights Reserved.

#include "E2E/MTFNetIDDerive.h"

#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "Engine/World.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"

namespace UE::MTF::Private
{
	UE::Net::FNetIDVariant MakeNetIDFromUObject(UObject* Object)
	{
		if (Object == nullptr)
		{
			return UE::Net::FNetIDVariant();
		}

		UWorld* World = Object->GetWorld();
		UNetDriver* NetDriver = World != nullptr ? World->GetNetDriver() : nullptr;
		if (NetDriver == nullptr)
		{
			return UE::Net::FNetIDVariant();
		}

		if (NetDriver->IsUsingIrisReplication())
		{
			UReplicationSystem* RepSys = NetDriver->GetReplicationSystem();
			UObjectReplicationBridge* Bridge = RepSys != nullptr ? Cast<UObjectReplicationBridge>(RepSys->GetReplicationBridge()) : nullptr;
			if (Bridge == nullptr)
			{
				return UE::Net::FNetIDVariant();
			}

			const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(Object);
			return Handle.IsValid() ? UE::Net::FNetIDVariant(Handle) : UE::Net::FNetIDVariant();
		}

		if (NetDriver->GetNetGuidCache().IsValid())
		{
			const FNetworkGUID GUID = NetDriver->GetNetGuidCache()->GetNetGUID(Object);
			return GUID.IsValid() ? UE::Net::FNetIDVariant(GUID) : UE::Net::FNetIDVariant();
		}

		return UE::Net::FNetIDVariant();
	}

	UObject* ResolveUObjectFromNetIDInWorld(const UE::Net::FNetIDVariant& NetID, UWorld* TargetWorld)
	{
		if (!NetID.IsValid() || TargetWorld == nullptr)
		{
			return nullptr;
		}

		UNetDriver* NetDriver = TargetWorld->GetNetDriver();
		if (NetDriver == nullptr)
		{
			return nullptr;
		}

		const UE::Net::FNetIDVariant::FVariantType Variant = NetID.GetVariant();
		if (Variant.IsType<UE::Net::FNetRefHandle>())
		{
			UReplicationSystem* RepSys = NetDriver->GetReplicationSystem();
			UObjectReplicationBridge* Bridge = RepSys != nullptr ? Cast<UObjectReplicationBridge>(RepSys->GetReplicationBridge()) : nullptr;
			return Bridge != nullptr ? Bridge->GetReplicatedObject(Variant.Get<UE::Net::FNetRefHandle>()) : nullptr;
		}

		if (Variant.IsType<FNetworkGUID>() && NetDriver->GetNetGuidCache().IsValid())
		{
			return NetDriver->GetNetGuidCache()->GetObjectFromNetGUID(Variant.Get<FNetworkGUID>(), /*bIgnoreMustBeMapped=*/true);
		}

		return nullptr;
	}
}
