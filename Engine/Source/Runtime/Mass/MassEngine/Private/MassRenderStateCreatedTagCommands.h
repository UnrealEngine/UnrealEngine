// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/Commands.h"
#include "Mass/DebuggerBreakpoints.h"
#include "Mass/Element.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityHandle.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityUtils.h"
#include "Misc/NotNull.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/NameTypes.h"

class UScriptStruct;

namespace UE::MassEngine::RenderState::Private
{
	/**
	 * The created-tag additions or removals deferred into one command buffer, batched per tag type.
	 * The passes and the helpers only know a kind's tag type at runtime,
	 * and FMassCommandBuffer::AddElements and RemoveElements push one command per call for runtime types.
	 * Operation is Add or Remove: push through the two aliases below.
	 */
	template<EMassCommandOperationType Operation>
	struct TMassCommandCreatedTags final : public FMassBatchedCommand
	{
		using Super = FMassBatchedCommand;

		static_assert(Operation == EMassCommandOperationType::Add || Operation == EMassCommandOperationType::Remove
			, "A created tag is only added or removed");

		TMassCommandCreatedTags()
#if CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG
			: Super(Operation, FName(bAddsTag ? TEXT("AddRenderStateCreatedTags") : TEXT("RemoveRenderStateCreatedTags")))
#else
			: Super(Operation)
#endif // CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG
		{
		}

#if WITH_MASSENTITY_DEBUG
		// FMassCommandBuffer::PushCommand calls these ahead of Add.
		static bool CheckBreakpoints(const FMassEntityHandle Entity, const TNotNull<const UScriptStruct*> TagType)
		{
			return CheckBreakpoints(TConstArrayView<FMassEntityHandle>(&Entity, 1), TagType);
		}

		static bool CheckBreakpoints(const TConstArrayView<FMassEntityHandle> Entities, const TNotNull<const UScriptStruct*> TagType)
		{
			using UE::Mass::Debug::FBreakpoint;
			if (LIKELY(!FBreakpoint::HasBreakpoint()))
			{
				return false;
			}

			const UScriptStruct* ElementType = TagType;
			return bAddsTag
				? FBreakpoint::CheckElementAddBreakpoints(Entities, ElementType)
				: FBreakpoint::CheckElementRemoveBreakpoints(Entities, ElementType);
		}
#endif // WITH_MASSENTITY_DEBUG

		void Add(const FMassEntityHandle Entity, const TNotNull<const UScriptStruct*> TagType)
		{
			FindOrAddBatch(TagType).Entities.Add(Entity);
			bHasWork = true;
		}

		void Add(const TConstArrayView<FMassEntityHandle> Entities, const TNotNull<const UScriptStruct*> TagType)
		{
			FindOrAddBatch(TagType).Entities.Append(Entities);
			bHasWork = true;
		}

		virtual void Run(FMassEntityManager& EntityManager) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_STR(bAddsTag ? "MassCommandAddRenderStateCreatedTags_Run" : "MassCommandRemoveRenderStateCreatedTags_Run");

			const FMassElementBitSet NoElements;
			for (const FTagBatch& Batch : Batches)
			{
				if (Batch.Entities.IsEmpty())
				{
					continue;
				}

				TArray<FMassArchetypeEntityCollection> EntityCollections;
				UE::Mass::Utils::CreateEntityCollections(EntityManager, Batch.Entities, FMassArchetypeEntityCollection::FoldDuplicates, EntityCollections);
				EntityManager.BatchChangeCompositionForEntities(EntityCollections, bAddsTag ? Batch.TagBitSet : NoElements, bAddsTag ? NoElements : Batch.TagBitSet);
			}
		}

		virtual void Reset() override
		{
			// A buffer flushed in place reuses this instance, so the batches keep their tag type and their allocation.
			for (FTagBatch& Batch : Batches)
			{
				Batch.Entities.Reset();
			}
			Super::Reset();
		}

		virtual SIZE_T GetAllocatedSize() const override
		{
			SIZE_T AllocatedSize = Batches.GetAllocatedSize();
			for (const FTagBatch& Batch : Batches)
			{
				AllocatedSize += Batch.Entities.GetAllocatedSize() + Batch.TagBitSet.GetAllocatedSize();
			}
			return AllocatedSize;
		}

#if CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG
		virtual int32 GetNumOperationsStat() const override
		{
			int32 NumOperations = 0;
			for (const FTagBatch& Batch : Batches)
			{
				NumOperations += Batch.Entities.Num();
			}
			return NumOperations;
		}
#endif // CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG

	private:
		struct FTagBatch
		{
			explicit FTagBatch(const TNotNull<const UScriptStruct*> InTagType)
				: TagType(InTagType)
			{
				// Run batches a composition change, which is not how a sparse element is added or removed.
				checkf(!UE::Mass::IsSparse(TagType), TEXT("The created tag %s must not be sparse"), *TagType->GetName());
				TagBitSet.Add(InTagType);
			}

			const UScriptStruct* TagType = nullptr;
			FMassElementBitSet TagBitSet;
			TArray<FMassEntityHandle> Entities;
		};

		FTagBatch& FindOrAddBatch(const TNotNull<const UScriptStruct*> TagType)
		{
			FTagBatch* Batch = Batches.FindByPredicate([TagType](const FTagBatch& Candidate)
				{
					return Candidate.TagType == TagType;
				});
			return Batch ? *Batch : Batches.Emplace_GetRef(TagType);
		}

		static constexpr bool bAddsTag = Operation == EMassCommandOperationType::Add;

		// One batch per kind's created tag type: a handful at most.
		TArray<FTagBatch, TInlineAllocator<4>> Batches;
	};

	/** Tags the entities whose create pass is done. */
	using FMassCommandAddCreatedTags = TMassCommandCreatedTags<EMassCommandOperationType::Add>;

	/** Clears the created tag of the entities whose render state is rebuilt or gone. */
	using FMassCommandRemoveCreatedTags = TMassCommandCreatedTags<EMassCommandOperationType::Remove>;

#if WITH_MASSENTITY_DEBUG
	// PushCommand skips a CheckBreakpoints it cannot call with its arguments, without an error.
	static_assert(UE::Mass::Debug::HasCheckBreakpoints<FMassCommandAddCreatedTags, const FMassEntityHandle&, const TNotNull<const UScriptStruct*>&>);
	static_assert(UE::Mass::Debug::HasCheckBreakpoints<FMassCommandRemoveCreatedTags, const TConstArrayView<FMassEntityHandle>&, const UScriptStruct* const&>);
#endif // WITH_MASSENTITY_DEBUG
} // UE::MassEngine::RenderState::Private
