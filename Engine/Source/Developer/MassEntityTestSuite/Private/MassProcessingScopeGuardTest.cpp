// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityManager.h"
#include "MassEntityTestTypes.h"
#include "MassEntityTypes.h"
#include "MassObserverManager.h"
#include "MassObserverNotificationTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::ProcessingScopeGuard
{
//-----------------------------------------------------------------------------
// Verifies that while FMassEntityManager::IsProcessing() == true (i.e. processors
// are mid-tick) every synchronous entity-mutation API:
//   - logs the "Synchronous API function ... called during mass processing" diag
//     (through testableCheckf / CHECK_SYNC_API[_RETURN]),
//   - returns a no-op value (invalid handle / dummy creation context),
//   - leaves entity state unchanged.
//
// Also documents the inverse contract: GetOrMakeCreationContext and
// GetOrMakeObserversLock are intentionally NOT guarded - they must remain
// callable mid-processing so external users can coordinate with Mass.
//-----------------------------------------------------------------------------
struct FSyncAPIsRefusedDuringProcessing : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		// Pre-create / pre-reserve everything we want to call destructive APIs on
		// before we open the processing scope. ReserveEntity itself doesn't
		// participate in the sync-API guard, but the more disciplined creation
		// helpers do, so we do that work up front.
		TArray<FMassEntityHandle> PreCreatedInts;
		EntityManager->BatchCreateEntities(IntsArchetype, 2, PreCreatedInts);
		AITEST_EQUAL(TEXT("Pre-scope batch create produced the expected entity count"), PreCreatedInts.Num(), 2);

		const FMassEntityHandle PreCreatedSingle = EntityManager->CreateEntity(FloatsArchetype);
		AITEST_TRUE(TEXT("Pre-scope single create yielded a valid handle"), PreCreatedSingle.IsValid());

		const FMassEntityHandle ReservedForBuildArchetype = EntityManager->ReserveEntity();
		const FMassEntityHandle ReservedForBuildFragments = EntityManager->ReserveEntity();
		const FMassEntityHandle ReservedForBatchCreate = EntityManager->ReserveEntity();

		{
			// Emulate "a processor is currently ticking" by holding a FScopedProcessing.
			// Identical to what FMassExecutor wraps around processor Execute() calls.
			FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
			AITEST_TRUE(TEXT("Manager reports IsProcessing while a processing scope is alive"), EntityManager->IsProcessing());

			// Non-guarded helpers must keep working during processing.
			// The Creation Context and Observers Lock helpers are explicitly *not*
			// gated by CHECK_SYNC_API so that processor code can still suspend
			// observer notifications mid-tick. Prove that here so the contract is
			// pinned by the test.
			{
				const TSharedRef<FMassEntityManager::FEntityCreationContext> CtxDuringProcessing
					= EntityManager->GetOrMakeCreationContext();
				AITEST_TRUE(TEXT("GetOrMakeCreationContext returns a usable context while IsProcessing")
					, CtxDuringProcessing->DebugAreEntityCollectionsUpToDate());
			}
			{
				const TSharedRef<FMassObserverManager::FObserverLock> ObserverLock
					= EntityManager->GetOrMakeObserversLock();
				AITEST_TRUE(TEXT("Observer manager reports IsLocked() after GetOrMakeObserversLock during processing")
					, EntityManager->GetObserverManager().IsLocked());
			}

			// Guarded mutation APIs must refuse to run.
			// Every call below funnels through CHECK_SYNC_API / CHECK_SYNC_API_RETURN
			// which both log the same "Synchronous API function ..." string. We open
			// one ensure scope that expects that string the right number of times.
			{
				constexpr int32 ExpectedSyncErrorCount = 8;
				MASS_SCOPED_ENSURE_TEST(TEXT("Synchronous API function"), ExpectedSyncErrorCount);

				// 1. CreateEntity(archetype) -> invalid handle, no entity added.
				const FMassEntityHandle CreatedFromArchetype = EntityManager->CreateEntity(IntsArchetype);
				AITEST_FALSE(TEXT("CreateEntity(archetype) must not produce a valid handle during processing")
					, CreatedFromArchetype.IsValid());

				// 2. CreateEntity(fragments) -> invalid handle.
				const FMassEntityHandle CreatedFromFragments = EntityManager->CreateEntity(MakeArrayView(&InstanceInt, 1));
				AITEST_FALSE(TEXT("CreateEntity(fragments) must not produce a valid handle during processing")
					, CreatedFromFragments.IsValid());

				// 3. BatchCreateEntities -> empty output array, dummy creation context.
				TArray<FMassEntityHandle> AttemptedBatch;
				const TSharedRef<FMassEntityManager::FEntityCreationContext> BatchCtx
					= EntityManager->BatchCreateEntities(IntsArchetype, 4, AttemptedBatch);
				AITEST_EQUAL(TEXT("BatchCreateEntities must not append entities during processing")
					, AttemptedBatch.Num(), 0);

				// 4. BatchCreateReservedEntities -> dummy creation context, reservation unchanged.
				const TArray<FMassEntityHandle> ReservedView{ ReservedForBatchCreate };
				const TSharedRef<FMassEntityManager::FEntityCreationContext> BatchReservedCtx
					= EntityManager->BatchCreateReservedEntities(IntsArchetype, ReservedView);
				AITEST_FALSE(TEXT("BatchCreateReservedEntities must not build the reserved entity during processing")
					, EntityManager->IsEntityBuilt(ReservedForBatchCreate));

				// 5. BuildEntity(archetype) -> void return; reservation must remain a reservation.
				EntityManager->BuildEntity(ReservedForBuildArchetype, FloatsArchetype);
				AITEST_FALSE(TEXT("BuildEntity(archetype) must not build the reserved entity during processing")
					, EntityManager->IsEntityBuilt(ReservedForBuildArchetype));

				// 6. BuildEntity(fragments) -> same expectation.
				EntityManager->BuildEntity(ReservedForBuildFragments, MakeArrayView(&InstanceInt, 1));
				AITEST_FALSE(TEXT("BuildEntity(fragments) must not build the reserved entity during processing")
					, EntityManager->IsEntityBuilt(ReservedForBuildFragments));

				// 7. DestroyEntity -> pre-existing entity must survive the call.
				EntityManager->DestroyEntity(PreCreatedSingle);
				AITEST_TRUE(TEXT("DestroyEntity must not destroy a pre-existing entity during processing")
					, EntityManager->IsEntityValid(PreCreatedSingle));

				// 8. BatchDestroyEntities -> same expectation across a list.
				EntityManager->BatchDestroyEntities(PreCreatedInts);
				AITEST_TRUE(TEXT("BatchDestroyEntities must not destroy the first entity during processing")
					, EntityManager->IsEntityValid(PreCreatedInts[0]));
				AITEST_TRUE(TEXT("BatchDestroyEntities must not destroy the second entity during processing")
					, EntityManager->IsEntityValid(PreCreatedInts[1]));
			}
		}

		// After leaving the processing scope, the same APIs must succeed.
		AITEST_FALSE(TEXT("IsProcessing returns to false once the processing scope is released")
			, EntityManager->IsProcessing());

		EntityManager->DestroyEntity(PreCreatedSingle);
		AITEST_FALSE(TEXT("DestroyEntity outside the processing scope actually removes the entity")
			, EntityManager->IsEntityValid(PreCreatedSingle));

		EntityManager->BatchDestroyEntities(PreCreatedInts);
		AITEST_FALSE(TEXT("BatchDestroyEntities outside the processing scope removes the first entity")
			, EntityManager->IsEntityValid(PreCreatedInts[0]));
		AITEST_FALSE(TEXT("BatchDestroyEntities outside the processing scope removes the second entity")
			, EntityManager->IsEntityValid(PreCreatedInts[1]));

		// Release the reservations that never got promoted to "built" so teardown
		// doesn't trip the storage's leak diagnostics.
		EntityManager->ReleaseReservedEntity(ReservedForBuildArchetype);
		EntityManager->ReleaseReservedEntity(ReservedForBuildFragments);
		EntityManager->ReleaseReservedEntity(ReservedForBatchCreate);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSyncAPIsRefusedDuringProcessing, "System.Mass.ProcessingScope.SyncAPIsRefused");

} // namespace UE::Mass::Test::ProcessingScopeGuard

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
