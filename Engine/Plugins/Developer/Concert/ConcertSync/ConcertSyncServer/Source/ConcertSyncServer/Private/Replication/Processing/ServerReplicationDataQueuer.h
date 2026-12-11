// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Misc/Guid.h"
#include "Replication/Processing/ReplicationDataQueuer.h"
#include "Templates/SharedPointer.h"

namespace UE::ConcertSyncServer::Replication
{
	class FConcertReplicationClient;
	
	/**
	 * Queues events for a specific client.
	 * TODO: Filters events by matching client and stream attributes.
	 */
	class FServerReplicationDataQueuer : public ConcertSyncCore::FReplicationDataQueuer
	{
	private:
		struct FPrivateToken { explicit FPrivateToken() = default; };

	public:
		
		static TSharedRef<FServerReplicationDataQueuer> Make(const FGuid& OwningClientEndpointId, ConcertSyncCore::FObjectReplicationCache& InReplicationCache UE_LIFETIMEBOUND);

		explicit FServerReplicationDataQueuer(FPrivateToken, const FGuid& OwningClientEndpointId);
		
		//~ Begin IReplicationCacheUser Interface
		virtual bool WantsToAcceptObject(const FConcertReplicatedObjectId& Object) const override;
		//~ End IReplicationCacheUser Interface

	private:

		/** The client for which this FServerReplicationDataQueuer exists. */
		const FGuid OwningClientEndpointId;
	};
}

