// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "Containers/ChunkedBitArray.h"
#include "Entity/ComponentConsumerIterator.h"
#include "Entity/EntityConsumerProxy.h"
#include "Templates/Requires.h"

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

		/** Dynamic-tag leaf: tests a user-defined one-shot tag (TEntityProducerProxy::TriggerTagData<TagType>) */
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

		/** Trait: can the expression only match entities deleted this window (a walk of leaving entities, like
		 *  ForeachDeletedEntities)? Conservative: a Not never counts, and an Or only when both sides do, as TRequiresCreated.
		 *  A mixed Or runs the valid walk, which skips the deleted entities a consumer already unbound: walk Deleted on its own for those. */
		template<typename T> struct TRequiresDeleted { static constexpr bool Value = false; };
		template<> struct TRequiresDeleted<TEntityLeaf<Private::EEntityTagType::Deleted>> { static constexpr bool Value = true; };
		template<typename L, typename R> struct TRequiresDeleted<TAnd<L, R>> { static constexpr bool Value = TRequiresDeleted<L>::Value || TRequiresDeleted<R>::Value; };
		template<typename L, typename R> struct TRequiresDeleted<TOr<L, R>> { static constexpr bool Value = TRequiresDeleted<L>::Value && TRequiresDeleted<R>::Value; };
	}

	template<typename EntityType>
	const Private::FChunkedBitArray* Private::TEntityConsumerProxy<EntityType>::GetComponentTagPtr(const int32 ComponentId, const EComponentTagType TagType) const
	{
		// Null for a component the consumer holds no store of yet (treated as an empty mask)
		const TConsumerBaseState<EntityType>* ComponentStore = ConsumerComponents.IsValidIndex(ComponentId) ? ConsumerComponents.Find(ComponentId) : nullptr;
		return ComponentStore ? (TagType == EComponentTagType::Valid ? &ComponentStore->GetValidBits() : &ComponentStore->GetDirtyBits()) : nullptr;
	}

	template<typename EntityType>
	const Private::FChunkedBitArray& Private::TEntityConsumerProxy<EntityType>::GetValidItems() const
	{
		return ConsumerEntities;
	}

	template<typename EntityType>
	const Private::FChunkedBitArray& Private::TEntityConsumerProxy<EntityType>::GetEntityTag(const EEntityTagType TagType) const
	{
		// Built-in tags always exist (fixed ids of EntityTags); zero-word = empty set.
		return EntityTags.GetBits(static_cast<int32>(TagType));
	}

	namespace Filter
	{
		// Every leaf is a stored per-entity mask, so the expression composes to the exact matching set with bitwise
		// AND/OR (NOT is valid-minus-child) and no per-element pass. Existing masks are combined by reference.

		// These helpers stay in Filter so their mutual recursion resolves through ADL on the leaf types.
		using Private::FChunkedBitArray;
		using Private::TEntityConsumerProxy;
		using Private::TProducerComponentState;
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
		const FChunkedBitArray& GetLeafTag(const TEntityConsumerProxy<EntityType>& Proxy, TComponentLeaf<ComponentType, TagType>)
		{
			const FChunkedBitArray* Tag = Proxy.GetComponentTagPtr(TProducerComponentState<EntityType, ComponentType>::TypeId, TagType);
			return Tag ? *Tag : EmptyTag();
		}

		template<typename EntityType, EEntityTagType TagType>
		const FChunkedBitArray& GetLeafTag(const TEntityConsumerProxy<EntityType>& Proxy, TEntityLeaf<TagType>)
		{
			// Exact per-entity tag (Dirty / Created / Deleted), filled during interpolation.
			return Proxy.GetEntityTag(TagType);
		}

		template<typename EntityType, typename TagType>
		const FChunkedBitArray& GetLeafTag(const TEntityConsumerProxy<EntityType>& Proxy, TDynamicTagLeaf<TagType>)
		{
			// Dynamic one-shot tag, window-unioned during interpolation; absent id = never triggered.
			const FChunkedBitArray* Tag = Proxy.GetEntityTagPtr(UE::StateStream::Private::GetTagTypeId<EntityType, TagType>());
			return Tag ? *Tag : EmptyTag();
		}

		/** Leaf: the accumulator is the referenced stored mask (single copy). */
		template<typename EntityType, typename LeafType UE_REQUIRES(TIsTagLeaf<LeafType>::Value)>
		void Evaluate(const TEntityConsumerProxy<EntityType>& Proxy, LeafType Leaf, FChunkedBitArray& Out)
		{
			Out = GetLeafTag(Proxy, Leaf);
		}

		template<typename EntityType, typename SourceType>
		void Evaluate(const TEntityConsumerProxy<EntityType>& Proxy, TSourceLeaf<SourceType>, FChunkedBitArray& Out)
		{
			// Whole-word build: the source partition's ids are whole 64-entity chunks == bitset words.
			// Freed-but-bound slots are excluded by QueryFilteredEntities' final AND with the valid set.
			Out.ClearAllBits();
			Proxy.BuildSourceTag(GetSourceTypeId<SourceType>(), Out);
		}

		/** Not: exact complement within the alive set: validItems minus the child's matches. */
		template<typename EntityType, typename ExprType>
		void Evaluate(const TEntityConsumerProxy<EntityType>& Proxy, TNot<ExprType>, FChunkedBitArray& Out)
		{
			FChunkedBitArray Child;
			Evaluate(Proxy, ExprType{}, Child);
			Out.CopyFrom(Proxy.GetValidItems());
			Child.ForEachSetWord([&Out](const int32 WordIndex, const uint64 Bits)
			{
				if (WordIndex < Out.GetNumWords())
				{
					Out.ClearWordBitsSingleWriter(WordIndex, Bits);
				}
			});
		}

		/** And (bAnd), else Or: the left side evaluated into the accumulator, then combined with the right, a leaf read in place */
		template<bool bAnd, typename EntityType, typename LhsType, typename RhsType>
		void EvaluateBinary(const TEntityConsumerProxy<EntityType>& Proxy, FChunkedBitArray& Out)
		{
			Evaluate(Proxy, LhsType{}, Out);
			const auto CombineWith = [&Out](const FChunkedBitArray& Rhs)
			{
				if constexpr (bAnd)
				{
					Out.CombineWithBitwiseAND(Rhs);
				}
				else
				{
					Out.CombineWithBitwiseOR(Rhs);
				}
			};
			if constexpr (TIsTagLeaf<RhsType>::Value)
			{
				CombineWith(GetLeafTag(Proxy, RhsType{}));
			}
			else
			{
				FChunkedBitArray Scratch;
				Evaluate(Proxy, RhsType{}, Scratch);
				CombineWith(Scratch);
			}
		}

		template<typename EntityType, typename LhsType, typename RhsType>
		void Evaluate(const TEntityConsumerProxy<EntityType>& Proxy, TAnd<LhsType, RhsType>, FChunkedBitArray& Out)
		{
			EvaluateBinary<true, EntityType, LhsType, RhsType>(Proxy, Out);
		}

		template<typename EntityType, typename LhsType, typename RhsType>
		void Evaluate(const TEntityConsumerProxy<EntityType>& Proxy, TOr<LhsType, RhsType>, FChunkedBitArray& Out)
		{
			EvaluateBinary<false, EntityType, LhsType, RhsType>(Proxy, Out);
		}
	}

	template<typename EntityType>
	template<typename FilterType, typename FunctionType>
	void Private::TEntityConsumerProxy<EntityType>::QueryFilteredEntities(const FilterType& InFilter, const FunctionType& Function) const
	{
		// Lock-free: reads the pointer-stable valid set + component/entity masks (see the StreamEntities concurrency model).

		// 1. Evaluate the filter to the exact matching set (one accumulator alloc; masks combined by ref).
		FChunkedBitArray Match;
		Filter::Evaluate(*this, InFilter, Match);

		// 2. Restrict to alive entities (clears any stale bits from component masks for freed slots).
		Match.CombineWithBitwiseAND(GetValidItems());

		// 3. Walk the matching entities directly; no per-element predicate is needed.
		TComponentIterator<EntityType> Iterator(*this);
		QueryEntityBits(Match, [this, &Function, &Iterator](const int32 EntityIndex, const bool bIsCreated, const bool bIsDeleted, const bool bIsDirty)
		{
			Iterator.EntityIndex = EntityIndex;
			Iterator.EntityData = &GetEntityData(EntityIndex);
			Function(Iterator, bIsCreated, bIsDeleted, bIsDirty);
		});
	}
}
