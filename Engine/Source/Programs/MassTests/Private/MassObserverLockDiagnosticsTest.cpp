// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "MassObserverLockTestUtils.h"

#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

// Remove-type observers are only useful before the data leaves the entity.
// In the buffered regime (mass.observers.DeliverRemovalsUnderLock off),
// a Remove or Destroy notification raised under a lock replays after the removal.
// Under a creation context it is dropped instead.
// Either way the observers registered for the affected types never see the data, and FMassObserverManager::OnCompositionChanged logs it.
// These specs pin that diagnostic, and its silence when the removed types have no Remove observers or the operation is additive.

namespace UE::Mass::LLT::ObserverLockDiagnostics
{
namespace
{

/**
 * These specs pin the buffered and dropped regimes mass.observers.DeliverRemovalsUnderLock replaces,
 * so the variable is forced off before each lock is taken.
 * A lock samples the variable once and keeps that regime for its lifetime.
 */
struct FScopedDeliverRemovalsOff
{
	FScopedDeliverRemovalsOff()
		: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("mass.observers.DeliverRemovalsUnderLock")))
	{
		// a renamed variable would leave the specs running against the ambient regime
		INFO("mass.observers.DeliverRemovalsUnderLock exists");
		REQUIRE(Variable != nullptr);
		bPrevious = Variable->GetBool();
		Variable->Set(false, ECVF_SetByCode);
		// a higher-priority setter (e.g. the command line) silently wins over SetByCode
		INFO("mass.observers.DeliverRemovalsUnderLock takes the forced value");
		REQUIRE_FALSE(Variable->GetBool());
	}

	~FScopedDeliverRemovalsOff()
	{
		Variable->Set(bPrevious, ECVF_SetByCode);
	}

	IConsoleVariable* Variable = nullptr;
	bool bPrevious = false;
};

using FDiagnosticCounter = FObserverLockDiagnosticCounter;

/**
 * FTestFragment_Float is observed for AddElement and for Remove, FTestFragment_Int for AddElement only, FTestFragment_Bool by nobody.
 * The Add-side observers exist so the silent specs exercise the operation gate rather than an empty overlap.
 * Executions count processor runs.
 * RemovedFloatEntities holds what the Float Remove observer's query matched,
 * which tells a skipped replay from one that ran against the post-move archetype.
 */
struct FLockDiagnosticsFixture : FMassLLTEntityFixture
{
	UMassLLTProcessorBase* FloatRemoveObserver = nullptr;
	UMassLLTProcessorBase* FloatAddObserver = nullptr;
	UMassLLTProcessorBase* IntAddObserver = nullptr;
	TArray<FMassEntityHandle> RemovedFloatEntities;
	int32 FloatRemoveExecutions = 0;
	int32 FloatAddExecutions = 0;
	int32 IntAddExecutions = 0;
	FMassArchetypeHandle BoolsArchetype;
	FScopedDeliverRemovalsOff DeliverRemovalsOff;

	FLockDiagnosticsFixture()
	{
		const UScriptStruct* BoolType = FTestFragment_Bool::StaticStruct();
		BoolsArchetype = EntityManager->CreateArchetype(MakeArrayView(&BoolType, 1));

		FloatRemoveObserver = MakeObserver(*FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::Remove, FloatRemoveExecutions);
		FloatRemoveObserver->ForEachEntityChunkExecutionFunction = [RemovedFloatEntitiesPtr = &RemovedFloatEntities](FMassExecutionContext& Context)
			{
				RemovedFloatEntitiesPtr->Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
			};
		FloatAddObserver = MakeObserver(*FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::AddElement, FloatAddExecutions);
		IntAddObserver = MakeObserver(*FTestFragment_Int::StaticStruct(), EMassObservedOperationFlags::AddElement, IntAddExecutions);
	}

	UMassLLTProcessorBase* MakeObserver(const UScriptStruct& ObservedType, const EMassObservedOperationFlags Operation, int32& Executions)
	{
		UMassLLTProcessorBase* Observer = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement(&ObservedType, EMassFragmentAccess::ReadOnly);
		// the processor outlives every test-body local, so the lambda captures fixture members and the processor itself
		Observer->ExecutionFunction = [Observer, ExecutionsPtr = &Executions](FMassEntityManager&, FMassExecutionContext& Context)
			{
				++(*ExecutionsPtr);
				Observer->EntityQuery.ForEachEntityChunk(Context, Observer->ForEachEntityChunkExecutionFunction);
			};
		EntityManager->GetObserverManager().AddObserverInstance(&ObservedType, Operation, Observer);
		return Observer;
	}
};

} // namespace

TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::RemoveUnderLockIsReported", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("Removing an observed fragment under a lock is reported once");
		CHECK(Reported.GetCount() == 1);
		INFO("The remove observer does not run while the lock is held");
		CHECK(FloatRemoveExecutions == 0);
	}
	// what the diagnostic warns about: the buffered replay runs after the move, so a query requiring the removed fragment matches nothing
	INFO("The replay runs the remove observer once the lock is released");
	CHECK(FloatRemoveExecutions == 1);
	INFO("The remove observer never sees the entity");
	CHECK(RemovedFloatEntities.Num() == 0);
}

TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::DestroyUnderLockIsReported", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->DestroyEntity(Entity);

		INFO("Destroying an entity with observed fragments under a lock is reported once");
		CHECK(Reported.GetCount() == 1);
		INFO("The remove observer does not run while the lock is held");
		CHECK(FloatRemoveExecutions == 0);
	}
	INFO("The entity is gone");
	CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	// the buffered replay runs after the destruction, so the handle resolves to nothing and the observer runs against an empty collection
	INFO("The replay runs the remove observer once the lock is released");
	CHECK(FloatRemoveExecutions == 1);
	INFO("The remove observer never sees the entity");
	CHECK(RemovedFloatEntities.Num() == 0);
}

TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::RemoveUnderCreationContextIsReported", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("Removing an observed fragment under a creation context is reported once");
		CHECK(Reported.GetCount() == 1);
	}
	INFO("The dropped notification never runs the remove observer");
	CHECK(FloatRemoveExecutions == 0);
}

TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::DestroyUnderCreationContextIsReported", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
		EntityManager->DestroyEntity(Entity);

		INFO("Destroying an entity with observed fragments under a creation context is reported once");
		CHECK(Reported.GetCount() == 1);
	}
	INFO("The entity is gone");
	CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	INFO("The dropped notification never runs the remove observer");
	CHECK(FloatRemoveExecutions == 0);
}

TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::UnobservedRemoveUnderLockIsSilent", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(BoolsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Bool::StaticStruct());
	}
	INFO("Removing a fragment nobody observes is not reported");
	CHECK(Reported.GetCount() == 0);
}

/** The overlap is taken against the Remove observers alone, not the union of every operation's observers. */
TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::RemoveOfAnAddOnlyObservedTypeUnderLockIsSilent", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsIntsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Int::StaticStruct());
	}
	INFO("Removing a fragment observed for Add only is not reported");
	CHECK(Reported.GetCount() == 0);
	INFO("The Add observer of the removed type never runs");
	CHECK(IntAddExecutions == 0);
	INFO("The Float remove observer never runs");
	CHECK(FloatRemoveExecutions == 0);
}

/**
 * The added type is observed for Add, so only the operation gate keeps the diagnostic quiet.
 * The buffered Add still replays at release.
 */
TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::AddUnderLockIsSilent", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("The add observer does not run while the lock is held");
		CHECK(FloatAddExecutions == 0);
	}
	INFO("An additive operation under a lock is not reported");
	CHECK(Reported.GetCount() == 0);
	INFO("The buffered Add replays once the lock is released");
	CHECK(FloatAddExecutions == 1);
}

/**
 * The buffered regime drops an Add raised under a creation context for an entity the context is not creating,
 * and the diagnostic covers removals only.
 * The immediate regime buffers and replays that Add instead,
 * pinned by Mass::Observer::LockDelivery::BatchAddUnderCreationContextReplaysOnlyOutsideEntities.
 */
TEST_CASE_METHOD(FLockDiagnosticsFixture, "Mass::Observer::LockDiagnostics::AddUnderCreationContextIsSilent", "[Mass][Observer][LockDiagnostics]")
{
	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
		EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
	}
	INFO("An additive operation under a creation context is not reported");
	CHECK(Reported.GetCount() == 0);
	INFO("The buffered regime drops the Add, so its observer never runs");
	CHECK(FloatAddExecutions == 0);
	const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(EntityManager->GetArchetypeForEntity(Entity));
	INFO("The fragment was added regardless");
	CHECK(Composition.Contains(FTestFragment_Float::StaticStruct()));
}

} // namespace UE::Mass::LLT::ObserverLockDiagnostics

UE_ENABLE_OPTIMIZATION_SHIP
