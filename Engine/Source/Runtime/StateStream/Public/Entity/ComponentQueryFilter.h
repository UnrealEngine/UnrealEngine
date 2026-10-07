// Copyright Epic Games, Inc. All Rights Reserved.
// HEADER_UNIT_SKIP - Internal to EntityStateStream.h (include that header instead; these siblings rely on its include order)
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header
// directly: it relies on the enums, debug helpers and sibling Entity headers that
// EntityStateStream.h provides in dependency order.

#include "Containers/ChunkedBitArray.h"

namespace UE::StateStream
{
	/** Compile-time boolean DSL selecting entities for QueryFilteredEntities / ForeachFilteredComponents,
	 *  reduced to one mask. Example: ((Dirty<FA> || Valid<FB>) && Dirty<FC>) || Created */
	namespace Filter
	{
		/** Per-component leaf: tests ComponentType's Valid or Dirty mask */
		template<typename ComponentType, Private::EComponentTagType TagType>
		struct TComponentLeaf {};

		/** Entity-level leaf: tests one of the built-in per-entity tags (Dirty / Created / Deleted) */
		template<Private::EEntityTagType TagType>
		struct TEntityLeaf {};

		/** Dynamic-tag leaf: tests a user-defined one-shot tag (TProducerProxy::TriggerTagData<TagType>) */
		template<typename TagType>
		struct TDynamicTagLeaf {};

		/** Source leaf: tests the entity id's source partition (exclusive, set at AddEntityData) */
		template<typename SourceType>
		struct TSourceLeaf {};

		/** Boolean combinators (stateless: types encode the expression tree) */
		template<typename LhsType, typename RhsType> struct TAnd {};
		template<typename LhsType, typename RhsType> struct TOr {};
		template<typename ExprType> struct TNot {};

		/** Trait: is T one of our filter nodes? Restricts the operator overloads below so they never
		 *  hijack the global &&/||/! for unrelated types. */
		template<typename T> struct TIsFilterNode { static constexpr bool Value = false; };
		template<typename C, Private::EComponentTagType M> struct TIsFilterNode<TComponentLeaf<C, M>> { static constexpr bool Value = true; };
		template<Private::EEntityTagType M> struct TIsFilterNode<TEntityLeaf<M>> { static constexpr bool Value = true; };
		template<typename T> struct TIsFilterNode<TDynamicTagLeaf<T>> { static constexpr bool Value = true; };
		template<typename S> struct TIsFilterNode<TSourceLeaf<S>> { static constexpr bool Value = true; };
		template<typename L, typename R> struct TIsFilterNode<TAnd<L, R>> { static constexpr bool Value = true; };
		template<typename L, typename R> struct TIsFilterNode<TOr<L, R>> { static constexpr bool Value = true; };
		template<typename E> struct TIsFilterNode<TNot<E>> { static constexpr bool Value = true; };

		/** Leaf factories. Usage: Valid<FFooComponent>, Dirty<FBarComponent> */
		template<typename ComponentType>
		inline constexpr TComponentLeaf<ComponentType, Private::EComponentTagType::Valid> Valid{};

		template<typename ComponentType>
		inline constexpr TComponentLeaf<ComponentType, Private::EComponentTagType::Dirty> Dirty{};

		/** Entity-level leaf constants. Updated covers any component change in the consumed window and also
		 *  includes Created and Deleted, so Updated && !Created is the "changed existing entity" set. */
		inline constexpr TEntityLeaf<Private::EEntityTagType::Created> Created{};
		inline constexpr TEntityLeaf<Private::EEntityTagType::Deleted> Deleted{};
		inline constexpr TEntityLeaf<Private::EEntityTagType::Dirty>   Updated{};

		/** Dynamic-tag leaf factory. Usage: Tagged<FTeleported> && Valid<FTransform> */
		template<typename TagType>
		inline constexpr TDynamicTagLeaf<TagType> Tagged{};

		/** Source leaf factory. Usage: Source<FFastGeoSource> && Dirty<FTransform>. NOT a stored-array
		 *  leaf (no TIsTagLeaf): the mask is built word-aligned from the source partition's chunks. */
		template<typename SourceType>
		inline constexpr TSourceLeaf<SourceType> Source{};

		/** Canonical stateless instance of each node type. The composition operators return a reference to
		 *  this instead of a fresh by-value node: the nodes carry no runtime state (only their type is
		 *  used, by Evaluate/TIsFilterNode), and returning an empty UDT by value is what trips MSVC C4686. */
		template<typename NodeType>
		inline constexpr NodeType GNode{};

		/** Composition operators. They participate only when both operands are filter nodes */
		template<typename LhsType, typename RhsType,
			typename = std::enable_if_t<TIsFilterNode<LhsType>::Value && TIsFilterNode<RhsType>::Value>>
		constexpr const TAnd<LhsType, RhsType>& operator&&(LhsType, RhsType) { return GNode<TAnd<LhsType, RhsType>>; }

		template<typename LhsType, typename RhsType,
			typename = std::enable_if_t<TIsFilterNode<LhsType>::Value && TIsFilterNode<RhsType>::Value>>
		constexpr const TOr<LhsType, RhsType>& operator||(LhsType, RhsType) { return GNode<TOr<LhsType, RhsType>>; }

		template<typename ExprType,
			typename = std::enable_if_t<TIsFilterNode<ExprType>::Value>>
		constexpr const TNot<ExprType>& operator!(ExprType) { return GNode<TNot<ExprType>>; }

		/** Trait: can the expression only match entities created this window (a binding walk, like
		 *  ForeachCreatedEntities)? Conservative: a Not never counts. */
		template<typename T> struct TRequiresCreated { static constexpr bool Value = false; };
		template<> struct TRequiresCreated<TEntityLeaf<Private::EEntityTagType::Created>> { static constexpr bool Value = true; };
		template<typename L, typename R> struct TRequiresCreated<TAnd<L, R>> { static constexpr bool Value = TRequiresCreated<L>::Value || TRequiresCreated<R>::Value; };
		template<typename L, typename R> struct TRequiresCreated<TOr<L, R>> { static constexpr bool Value = TRequiresCreated<L>::Value && TRequiresCreated<R>::Value; };
	}

	template<typename EntityType>
	const Private::FChunkedBitArray* Private::TConsumerProxy<EntityType>::GetComponentTagPtr(const int32 ComponentId, const EComponentTagType TagType) const
	{
		// GetPtr is bucket-tolerant: nullptr when the component isn't covered (treated as an empty mask).
		return EntityAccessor.ComponentTags[static_cast<uint8>(TagType)].GetPtr(ComponentId);
	}

	template<typename EntityType>
	const Private::FChunkedBitArray& Private::TConsumerProxy<EntityType>::GetValidItems() const
	{
		return ConsumerEntities;
	}

	template<typename EntityType>
	const Private::FChunkedBitArray& Private::TConsumerProxy<EntityType>::GetEntityTag(const EEntityTagType TagType) const
	{
		// Built-in tags always exist (FEntityAccessor::InitBuiltinEntityTags); zero-word = empty set.
		return EntityAccessor.EntityTag(TagType);
	}

	namespace Filter
	{
		// Every leaf is a stored per-entity mask, so the expression composes to the exact matching set with bitwise
		// AND/OR (NOT is valid-minus-child) and no per-element pass. Existing masks are combined by reference.

		// These helpers stay in Filter so their mutual recursion resolves through ADL on the leaf types.
		using Private::FChunkedBitArray;
		using Private::TConsumerProxy;
		using Private::TComponentArray;
		using Private::EComponentTagType;
		using Private::EEntityTagType;

		/** Shared empty mask for absent component leaves (size 0; under MaxSize: AND clears, OR no-op). */
		inline const FChunkedBitArray& EmptyTag()
		{
			static const FChunkedBitArray GEmpty;
			return GEmpty;
		}

		/** Is this node a leaf backed directly by a stored array (so it can be referenced, no recursion)? */
		template<typename T> struct TIsTagLeaf { static constexpr bool Value = false; };
		template<typename C, EComponentTagType M> struct TIsTagLeaf<TComponentLeaf<C, M>> { static constexpr bool Value = true; };
		template<EEntityTagType M> struct TIsTagLeaf<TEntityLeaf<M>> { static constexpr bool Value = true; };
		template<typename T> struct TIsTagLeaf<TDynamicTagLeaf<T>> { static constexpr bool Value = true; };

		/** Reference to the exact stored mask backing a leaf node (no allocation). */
		template<typename EntityType, typename ComponentType, EComponentTagType TagType>
		const FChunkedBitArray& GetLeafTag(const TConsumerProxy<EntityType>& Proxy, TComponentLeaf<ComponentType, TagType>)
		{
			const FChunkedBitArray* Tag = Proxy.GetComponentTagPtr(TComponentArray<EntityType, ComponentType>::TypeId, TagType);
			return Tag ? *Tag : EmptyTag();
		}

		template<typename EntityType, EEntityTagType TagType>
		const FChunkedBitArray& GetLeafTag(const TConsumerProxy<EntityType>& Proxy, TEntityLeaf<TagType>)
		{
			// Exact per-entity tag (Dirty / Created / Deleted), filled during interpolation.
			return Proxy.GetEntityTag(TagType);
		}

		template<typename EntityType, typename TagType>
		const FChunkedBitArray& GetLeafTag(const TConsumerProxy<EntityType>& Proxy, TDynamicTagLeaf<TagType>)
		{
			// Dynamic one-shot tag, window-unioned during interpolation; absent id = never triggered.
			const FChunkedBitArray* Tag = Proxy.GetEntityTagPtr(UE::StateStream::Private::GetTagTypeId<EntityType, TagType>());
			return Tag ? *Tag : EmptyTag();
		}

		/** Leaf: the accumulator is the referenced stored mask (single copy). */
		template<typename EntityType, typename ComponentType, EComponentTagType TagType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TComponentLeaf<ComponentType, TagType> Node, FChunkedBitArray& Out)
		{
			Out = GetLeafTag(Proxy, Node);
		}

		template<typename EntityType, EEntityTagType TagType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TEntityLeaf<TagType> Node, FChunkedBitArray& Out)
		{
			Out = GetLeafTag(Proxy, Node);
		}

		template<typename EntityType, typename TagType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TDynamicTagLeaf<TagType> Node, FChunkedBitArray& Out)
		{
			Out = GetLeafTag(Proxy, Node);
		}

		template<typename EntityType, typename SourceType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TSourceLeaf<SourceType>, FChunkedBitArray& Out)
		{
			// Whole-word build: the source partition's ids are whole 64-entity chunks == bitset words.
			// Freed-but-bound slots are excluded by QueryFilteredEntities' final AND with the valid set.
			Out.ClearAllBits();
			Proxy.BuildSourceTag(GetSourceTypeId<SourceType>(), Out);
		}

		/** Not: exact complement within the alive set: validItems minus the child's matches. */
		template<typename EntityType, typename ExprType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TNot<ExprType>, FChunkedBitArray& Out)
		{
			FChunkedBitArray Child;
			Evaluate(Proxy, ExprType{}, Child);
			Out.CopyFrom(Proxy.GetValidItems());
			for (auto It = Child.IterateSetBits(); It; ++It)
			{
				const int32 EntityIndex = It.GetIndex();
				if (Out.IsValidIndex(EntityIndex))
				{
					Out.ClearBit(EntityIndex);
				}
			}
		}

		template<typename EntityType, typename LhsType, typename RhsType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TAnd<LhsType, RhsType>, FChunkedBitArray& Out)
		{
			Evaluate(Proxy, LhsType{}, Out);
			if constexpr (TIsTagLeaf<RhsType>::Value)
			{
				Out.CombineWithBitwiseAND(GetLeafTag(Proxy, RhsType{}));
			}
			else
			{
				FChunkedBitArray Scratch;
				Evaluate(Proxy, RhsType{}, Scratch);
				Out.CombineWithBitwiseAND(Scratch);
			}
		}

		template<typename EntityType, typename LhsType, typename RhsType>
		void Evaluate(const TConsumerProxy<EntityType>& Proxy, TOr<LhsType, RhsType>, FChunkedBitArray& Out)
		{
			Evaluate(Proxy, LhsType{}, Out);
			if constexpr (TIsTagLeaf<RhsType>::Value)
			{
				Out.CombineWithBitwiseOR(GetLeafTag(Proxy, RhsType{}));
			}
			else
			{
				FChunkedBitArray Scratch;
				Evaluate(Proxy, RhsType{}, Scratch);
				Out.CombineWithBitwiseOR(Scratch);
			}
		}
	}

	template<typename EntityType>
	template<typename FilterType, typename FunctionType>
	void Private::TConsumerProxy<EntityType>::QueryFilteredEntities(const FilterType& InFilter, const FunctionType& SystemFunction) const
	{
		// Lock-free: reads the pointer-stable valid set + component/entity masks (see the StreamEntities concurrency model).

		// 1. Evaluate the filter to the exact matching set (one accumulator alloc; masks combined by ref).
		FChunkedBitArray Match;
		Filter::Evaluate(*this, InFilter, Match);
		
		// 2. Restrict to alive entities (clears any stale bits from component masks for freed slots).
		Match.CombineWithBitwiseAND(GetValidItems());

		// 3. Iterate the matching entities directly; no per-element predicate is needed.
		TComponentIterator<EntityType> Iterator(*this);
		for (auto It = Match.IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			const EntityType& EntityData = StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex];
			Iterator.EntityIndex = EntityIndex;
			Iterator.EntityData = &EntityData;
			SystemFunction(EntityData, EntityIndex, Iterator);
		}
	}
}
