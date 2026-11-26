// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateStream/StateStreamTypes.h"
#include "StateStreamConsumer.h"
#include "StateStreamTypeId.h"

#include <type_traits>

namespace UE::StateStream
{
	namespace Private
	{
		/** True when TEntitySceneDataId names an id type for EntityType. The gate below and GetSceneDataId() key
		 *  off this SAME trait, so they cannot disagree: an entity type that can be asked for its id is gated on
		 *  having one, and one that cannot is visited unconditionally. */
		template<typename EntityType, typename = void>
		struct TBindsSceneData : std::false_type {};

		template<typename EntityType>
		struct TBindsSceneData<EntityType, std::void_t<typename TEntitySceneDataId<EntityType>::Type>> : std::true_type {};
	}

	/** A walk context that also carries the scene data bound to the entity. A callable of an FRenderStateStreamConsumer walk
	 *  taking it as its second parameter, instead of TEntityConsumerContext, gets SceneDataId filled in rather than asking
	 *  GetSceneDataId. Only for entity types with a TEntitySceneDataId, and not in created walks: those entities are unbound. */
	template<typename EntityType>
	struct TRenderEntityContext : public TEntityConsumerContext<EntityType>
	{
		/** The id type TEntitySceneDataId declares for EntityType. */
		using FSceneDataId = typename TEntitySceneDataId<EntityType>::Type;

		/** The scene data bound to the entity the walk is visiting. */
		FSceneDataId SceneDataId;

		/** The walk's own context, and the scene data bound to its entity. */
		TRenderEntityContext(const TEntityConsumerContext<EntityType>& ConsumerContext, const FSceneDataId InSceneDataId)
		:	TEntityConsumerContext<EntityType>(ConsumerContext)
		,	SceneDataId(InSceneDataId)
		{
		}
	};

	namespace Private
	{
		/** True for a TRenderEntityContext, the context type the render walks fill the scene data id of. */
		template<typename ContextType>
		struct TIsRenderEntityContext : std::false_type {};

		template<typename EntityType>
		struct TIsRenderEntityContext<TRenderEntityContext<EntityType>> : std::true_type {};
	}

	/** Consumer that reads its lanes on the render thread, and owns the binding between an entity and
	 *  the scene-side data allocated for it.
	 *
	 *  Batches are carried over through the render command queue rather than a plain hand-off queue, so
	 *  render work enqueued alongside a tick sees exactly that tick. The binding map (entity index <->
	 *  persistent scene data index, both directions) lives here because the entities it keys off are
	 *  reachable only through the lanes this consumer subscribed to. */
	class FRenderStateStreamConsumer
	:	public FStateStreamConsumer
	,	public TEntityConsumerQueries<FRenderStateStreamConsumer>
	{
	public:
		explicit FRenderStateStreamConsumer(TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> InManager)
		:	FStateStreamConsumer(MoveTemp(InManager), UE::StateStream::GetConsumerTypeId<FRenderConsumerType>())
		{
		}
		virtual ~FRenderStateStreamConsumer() override
		{
			Shutdown();
		}

		/** What the render side allocated for one entity. */
		struct FEntityRenderData
		{
			/** Persistent index of the render data, or INDEX_NONE while the entity has none. */
			int32 PersistentIndex = INDEX_NONE;
		};

		//~ Begin FStateStreamConsumer interface
		virtual void PublishProducerTicks(uint32 LaneId, TArray<FPublishedProducerTick>&& Batch) override;
		//~ End FStateStreamConsumer interface

		/** Makes room for the render data bindings of the entity types EntityTypeIds (GetEntityTypeId), whose streams the scene subscribes to.
		 *  Render thread, outside any scene update: the per-type arrays only grow here, while no scene extension task reads them. */
		void AddRenderEntityTypes(TConstArrayView<int32> EntityTypeIds)
		{
			for (const int32 TypeId : EntityTypeIds)
			{
				if (TypeId >= RenderData.Num())
				{
					RenderData.SetNum(TypeId + 1);
					EntityMapping.SetNum(TypeId + 1);
				}
			}
		}

		/** Bind an entity to the render data allocated for it. PersistentIndex may be INDEX_NONE, which
		 *  records the entity as seen but still unbound. */
		template<typename EntityType>
		void AddRenderData(const uint32 EntityIndex, const int32 PersistentIndex = INDEX_NONE);

		/** Unbind an entity, clearing both directions of the mapping. */
		template<typename EntityType>
		void RemoveRenderData(const uint32 EntityIndex);

		/** Render index bound to an entity, or INDEX_NONE. */
		template<typename EntityType>
		int32 GetRenderIndex(const uint32 EntityIndex) const;

		/** The entity a render index belongs to, or INDEX_NONE. */
		template<typename EntityType>
		int32 GetEntityIndex(const uint32 PersistentIndex) const;

		/** Component data for the entity bound to a piece of scene data, or false when nothing is bound
		 *  to it. For code that walks scene data rather than entities and needs to reach back. */
		template<typename EntityType, typename ComponentType>
		bool ExtractRenderComponent(const uint32 PersistentIndex, ComponentType& OutComponentData) const
		{
			return ExtractComponentData<EntityType, ComponentType>(GetEntityIndex<EntityType>(PersistentIndex), OutComponentData);
		}

		/** The scene data bound to the entity a walk is visiting, typed as TEntitySceneDataId declares it.
		 *  Always valid inside a walk, because the gate below admits only entities that have it - except
		 *  in a created walk, where it is INDEX_NONE by definition, and in a deleted walk, where it is INDEX_NONE for an entity
		 *  that left its scene data before its deletion was consumed, or never had any. */
		template<typename EntityType>
		typename TEntitySceneDataId<EntityType>::Type GetSceneDataId(const TEntityConsumerContext<EntityType>& Context) const
		{
			return typename TEntitySceneDataId<EntityType>::Type(GetRenderIndex<EntityType>(Context.EntityIndex));
		}

		/** The walks of TEntityConsumerQueries. Each also takes a callable whose second parameter is a TRenderEntityContext,
		 *  which then gets the scene data bound to the visited entity. */
		template<typename FunctionType> void ForeachValidEntities(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachValidEntities(WithSceneDataId(VisitFunction));
		}
		/** See ForeachValidEntities. */
		template<typename FunctionType> void ForeachDirtyEntities(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachDirtyEntities(WithSceneDataId(VisitFunction));
		}
		/** Created entities are unbound, so a created walk takes no TRenderEntityContext. */
		template<typename FunctionType> void ForeachCreatedEntities(const FunctionType& VisitFunction) const
		{
			static_assert(!Private::TIsRenderEntityContext<Private::TSecondArgOf<FunctionType>>::value, "A created entity has no scene data yet");
			FEntityQueries::ForeachCreatedEntities(VisitFunction);
		}
		/** See ForeachValidEntities. */
		template<typename FunctionType> void ForeachDeletedEntities(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachDeletedEntities(WithSceneDataId(VisitFunction));
		}
		/** See ForeachValidEntities. */
		template<typename FunctionType> void ForeachValidComponents(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachValidComponents(WithSceneDataId(VisitFunction));
		}
		/** See ForeachValidEntities. */
		template<typename FunctionType> void ForeachDirtyComponents(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachDirtyComponents(WithSceneDataId(VisitFunction));
		}
		/** See ForeachValidEntities. A filter restricted to created entities takes no TRenderEntityContext. */
		template<typename FilterType, typename FunctionType>
		void ForeachFilteredComponents(const FilterType& ComponentFilter, const FunctionType& VisitFunction) const
		{
			static_assert(!Filter::TRequiresCreated<FilterType>::Value || !Private::TIsRenderEntityContext<Private::TSecondArgOf<FunctionType>>::value,
				"A created entity has no scene data yet");
			FEntityQueries::ForeachFilteredComponents(ComponentFilter, WithSceneDataId(VisitFunction));
		}
		/** See ForeachValidEntities. */
		template<typename TagType, typename FunctionType>
		void ForeachTaggedEntities(const FunctionType& VisitFunction) const
		{
			FEntityQueries::ForeachTaggedEntities<TagType>(WithSceneDataId(VisitFunction));
		}

		/** The gate TEntityConsumerQueries asks per entity: created walks visit only unbound entities, deleted walks every entity
		 *  (one may have left its scene data before its deletion is consumed: check GetSceneDataId), every other walk only bound
		 *  ones. Entity types without scene data are not gated. */
		template<typename EntityType>
		bool IsQueryValid(const TEntityConsumerContext<EntityType>& Context, const EFilterDataState DataState) const
		{
			if constexpr (Private::TBindsSceneData<EntityType>::value)
			{
				if (DataState == EFilterDataState::Deleted)
				{
					return true;
				}
				const bool bWantsBound = DataState != EFilterDataState::Created;
				return (GetRenderIndex<EntityType>(Context.EntityIndex) != INDEX_NONE) == bWantsBound;
			}
			else
			{
				return true;
			}
		}

	private:
		/** The walks the ones above forward to. */
		using FEntityQueries = TEntityConsumerQueries<FRenderStateStreamConsumer>;

		/** VisitFunction itself, or, when it takes a TRenderEntityContext, a callable that builds that context from the walk's own
		 *  and passes it on. The callable refers to VisitFunction, so it must not outlive the walk call. */
		template<typename FunctionType>
		decltype(auto) WithSceneDataId(const FunctionType& VisitFunction) const
		{
			using ContextType = Private::TSecondArgOf<FunctionType>;
			if constexpr (Private::TIsRenderEntityContext<ContextType>::value)
			{
				using EntityType = typename ContextType::FEntityType;
				using WalkDataType = Private::TFirstArgOf<FunctionType>;
				return [this, &VisitFunction](const WalkDataType& WalkData, const TEntityConsumerContext<EntityType>& ConsumerContext)
				{
					VisitFunction(WalkData, ContextType(ConsumerContext, GetSceneDataId(ConsumerContext)));
				};
			}
			else
			{
				return (VisitFunction);
			}
		}

		/** Render-side data per entity type, indexed by entity index. One per subscribed entity type (AddRenderEntityTypes), grown only when
		 *  a subscription is claimed: a type binding its first entity never moves another type's array under a scene extension task reading
		 *  it (an annotation task while the first primitives bind). */
		TArray<TArray<FEntityRenderData>> RenderData;

		/** The inverse mapping, per entity type: persistent index -> entity index. Sized with RenderData. */
		TArray<TArray<int32>> EntityMapping;
	};

	template<typename EntityType>
	void FRenderStateStreamConsumer::AddRenderData(const uint32 EntityIndex, const int32 PersistentIndex)
	{
		static const int32 TypeId = GetEntityTypeId<EntityType>();
		if (TypeId < 0)
		{
			return;
		}

		checkf(RenderData.IsValidIndex(TypeId), TEXT("Entity type %d binds render data without a subscription (AddStateStreams<EntityType>)"), TypeId);

		RenderData[TypeId].PadToNum(EntityIndex + 1, {INDEX_NONE});

		// Rebinding must drop the old reverse entry, or the old index would keep resolving to this entity. Only
		// while it is still ours: the old index may already belong to another entity.
		const int32 PreviousPersistentIndex = RenderData[TypeId][EntityIndex].PersistentIndex;
		if (PreviousPersistentIndex != PersistentIndex && EntityMapping[TypeId].IsValidIndex(PreviousPersistentIndex)
			&& EntityMapping[TypeId][PreviousPersistentIndex] == static_cast<int32>(EntityIndex))
		{
			EntityMapping[TypeId][PreviousPersistentIndex] = INDEX_NONE;
		}
		RenderData[TypeId][EntityIndex] = {PersistentIndex};

		if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
		{
			UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d]-Setting render data | Index=%d | Time=[%f]",
				EntityType::DebugName, EntityIndex, PersistentIndex, static_cast<double>(GetInterpolationTime()));
		}

		if (PersistentIndex != INDEX_NONE)
		{
			EntityMapping[TypeId].PadToNum(PersistentIndex + 1, INDEX_NONE);
			EntityMapping[TypeId][PersistentIndex] = EntityIndex;
		}
	}

	template<typename EntityType>
	void FRenderStateStreamConsumer::RemoveRenderData(const uint32 EntityIndex)
	{
		static const int32 TypeId = GetEntityTypeId<EntityType>();
		if (TypeId < 0 || !RenderData.IsValidIndex(TypeId) || !RenderData[TypeId].IsValidIndex(EntityIndex))
		{
			return;
		}

		// Only while the index is still ours, as in AddRenderData: it may already be bound to another entity.
		const int32 PersistentIndex = RenderData[TypeId][EntityIndex].PersistentIndex;
		if (EntityMapping.IsValidIndex(TypeId) && EntityMapping[TypeId].IsValidIndex(PersistentIndex)
			&& EntityMapping[TypeId][PersistentIndex] == static_cast<int32>(EntityIndex))
		{
			EntityMapping[TypeId][PersistentIndex] = INDEX_NONE;
		}

		if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
		{
			UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d]-Clearing render data | Time=[%f]",
				EntityType::DebugName, EntityIndex, static_cast<double>(GetInterpolationTime()));
		}

		RenderData[TypeId][EntityIndex].PersistentIndex = INDEX_NONE;
	}

	template<typename EntityType>
	int32 FRenderStateStreamConsumer::GetRenderIndex(const uint32 EntityIndex) const
	{
		static const int32 TypeId = GetEntityTypeId<EntityType>();
		if (TypeId >= 0 && RenderData.IsValidIndex(TypeId) && RenderData[TypeId].IsValidIndex(EntityIndex))
		{
			return RenderData[TypeId][EntityIndex].PersistentIndex;
		}
		return INDEX_NONE;
	}

	template<typename EntityType>
	int32 FRenderStateStreamConsumer::GetEntityIndex(const uint32 PersistentIndex) const
	{
		static const int32 TypeId = GetEntityTypeId<EntityType>();
		if (TypeId >= 0 && EntityMapping.IsValidIndex(TypeId) && EntityMapping[TypeId].IsValidIndex(PersistentIndex))
		{
			return EntityMapping[TypeId][PersistentIndex];
		}
		return INDEX_NONE;
	}
}
