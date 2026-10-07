// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityStateStream.h"
#include "StateStreamTestLane.h"
#include "StateStreamTypeId.h"

// Lets tests reach the proxy layer that TEntityStateStream keeps private (tick counts, stored components).
namespace UE::StateStream
{
	template<typename EntityType>
	Private::TProducerProxy<EntityType>& GetProducerProxy(TEntityStateStream<EntityType>& StateStream)
	{
		return static_cast<Private::TProducerProxy<EntityType>&>(StateStream.GetProducerProxy());
	}

	/** Defaults to the proxy the test consumers read. */
	template<typename EntityType>
	Private::TConsumerProxy<EntityType>& GetConsumerProxy(TEntityStateStream<EntityType>& StateStream, uint32 ConsumerTypeId = GetConsumerTypeId<FTestConsumerType>())
	{
		return static_cast<Private::TConsumerProxy<EntityType>&>(StateStream.GetConsumerProxy(ConsumerTypeId));
	}
}
