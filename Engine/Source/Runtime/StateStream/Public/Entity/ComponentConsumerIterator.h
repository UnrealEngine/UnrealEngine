// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "CoreTypes.h"
#include "Entity/EntityComponentUtils.h"

namespace UE::StateStream
{
	/** Per-entity view handed to filtered walks, re-pointed at each entity they visit. */
	template<typename EntityType>
	struct TComponentIterator
	{
		friend Private::TEntityConsumerProxy<EntityType>;

		explicit TComponentIterator(const Private::TEntityConsumerProxy<EntityType>& InProxy) : Proxy(InProxy) {}
		
		/** Index of the entity the iterator currently points at */
		int32 GetEntityIndex() const { return EntityIndex; }

		/** Entity the iterator currently points at */
		const EntityType& GetEntityData() const { return *EntityData; }

		/** Get the interpolated render component data by const reference */
		template<typename ComponentType>
		const ComponentType& GetComponentData() const { return Proxy.template GetComponentData<ComponentType>(EntityIndex); }

		/** Check if the current entity has a valid instance of the component */
		template<typename ComponentType>
		bool HasValidComponent() const { return Proxy.template HasValidComponent<ComponentType>(EntityIndex); }

		/** Check if the current entity's component is dirty */
		template<typename ComponentType>
		bool HasDirtyComponent() const { return Proxy.template HasDirtyComponent<ComponentType>(EntityIndex); }
		
		/** Check if the current entity's source type matches SourceType */
		template<typename SourceType>
		bool HasSourceType() const { return Proxy.GetSourceType(EntityIndex) == GetSourceTypeId<SourceType>(); }

	private:
		/** Render proxy the iterator reads from */
		const Private::TEntityConsumerProxy<EntityType>& Proxy;

		/** Entity index the iterator currently points at */
		int32 EntityIndex = INDEX_NONE;

		/** Entity data the iterator currently points at */
		const EntityType* EntityData = nullptr;
	};
}
