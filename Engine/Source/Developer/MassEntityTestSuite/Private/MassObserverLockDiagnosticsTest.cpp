// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::ObserverLockDiagnostics
{
// Remove-type observers are only useful before the data leaves the entity.
// In the buffered regime (mass.observers.DeliverRemovalsUnderLock off) a Remove or Destroy notification raised under a lock replays after the removal.
// Under a creation context it is dropped instead.
// Either way the observers registered for the affected types never see the data, and FMassObserverManager::OnCompositionChanged logs it.
// These specs pin that diagnostic, and its silence when the removed types have no Remove observers or the operation is additive.

using FDiagnosticCounter = UE::Mass::Testing::FObserverLockDiagnosticCounter;
/** These specs pin the buffered and dropped regimes mass.observers.DeliverRemovalsUnderLock replaces, so the variable is forced off before each lock is taken. */
using FScopedDeliverRemovalsOff = UE::Mass::Testing::FScopedDeliverRemovalsUnderLock;

/**
 * FTestFragment_Float is observed for AddElement and for Remove, FTestFragment_Int for AddElement only, FTestFragment_Bool by nobody.
 * The Add-side observers exist so the silent specs exercise the operation gate rather than an empty overlap.
 * Executions count processor runs.
 * RemovedFloatEntities holds what the Float Remove observer's query matched, which tells a skipped replay from one that ran against the post-move archetype.
 */
struct FLockDiagnosticsTestBase : FEntityTestBase
{
	UMassTestProcessorBase* FloatRemoveObserver = nullptr;
	UMassTestProcessorBase* FloatAddObserver = nullptr;
	UMassTestProcessorBase* IntAddObserver = nullptr;
	TArray<FMassEntityHandle> RemovedFloatEntities;
	int32 FloatRemoveExecutions = 0;
	int32 FloatAddExecutions = 0;
	int32 IntAddExecutions = 0;
	FMassArchetypeHandle BoolsArchetype;
	TUniquePtr<FScopedDeliverRemovalsOff> DeliverRemovalsOff;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp() == false)
		{
			return false;
		}
		DeliverRemovalsOff = MakeUnique<FScopedDeliverRemovalsOff>(/*bEnable=*/false);

		const UScriptStruct* BoolType = FTestFragment_Bool::StaticStruct();
		BoolsArchetype = EntityManager->CreateArchetype(MakeArrayView(&BoolType, 1));

		FloatRemoveObserver = MakeObserver(*FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::Remove, FloatRemoveExecutions);
		FloatRemoveObserver->ForEachEntityChunkExecutionFunction = [RemovedFloatEntitiesPtr = &RemovedFloatEntities](FMassExecutionContext& Context)
			{
				RemovedFloatEntitiesPtr->Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
			};
		FloatAddObserver = MakeObserver(*FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::AddElement, FloatAddExecutions);
		IntAddObserver = MakeObserver(*FTestFragment_Int::StaticStruct(), EMassObservedOperationFlags::AddElement, IntAddExecutions);

		return true;
	}

	UMassTestProcessorBase* MakeObserver(const UScriptStruct& ObservedType, const EMassObservedOperationFlags Operation, int32& Executions)
	{
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement(&ObservedType, EMassFragmentAccess::ReadOnly);
		// the processor outlives every InstantTest local, so the lambda captures fixture members and the processor itself
		Observer->ExecutionFunction = [Observer, ExecutionsPtr = &Executions](FMassEntityManager&, FMassExecutionContext& Context)
			{
				++(*ExecutionsPtr);
				Observer->EntityQuery.ForEachEntityChunk(Context, Observer->ForEachEntityChunkExecutionFunction);
			};
		EntityManager->GetObserverManager().AddObserverInstance(&ObservedType, Operation, Observer);
		return Observer;
	}
};

struct FRemoveUnderLockIsReported : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("Removing an observed fragment under a lock is reported once", Reported.GetCount(), 1);
			AITEST_EQUAL("The remove observer does not run while the lock is held", FloatRemoveExecutions, 0);
		}
		// what the diagnostic warns about: the buffered replay runs after the move, so a query requiring the removed fragment matches nothing
		AITEST_EQUAL("The replay runs the remove observer once the lock is released", FloatRemoveExecutions, 1);
		AITEST_EQUAL("The remove observer never sees the entity", RemovedFloatEntities.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderLockIsReported, "System.Mass.Observer.LockDiagnostics.RemoveUnderLockIsReported");

struct FDestroyUnderLockIsReported : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->DestroyEntity(Entity);

			AITEST_EQUAL("Destroying an entity with observed fragments under a lock is reported once", Reported.GetCount(), 1);
			AITEST_EQUAL("The remove observer does not run while the lock is held", FloatRemoveExecutions, 0);
		}
		AITEST_FALSE("The entity is gone", EntityManager->IsEntityValid(Entity));
		// the buffered replay runs after the destruction, so the handle resolves to nothing and the observer runs against an empty collection
		AITEST_EQUAL("The replay runs the remove observer once the lock is released", FloatRemoveExecutions, 1);
		AITEST_EQUAL("The remove observer never sees the entity", RemovedFloatEntities.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDestroyUnderLockIsReported, "System.Mass.Observer.LockDiagnostics.DestroyUnderLockIsReported");

struct FRemoveUnderCreationContextIsReported : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("Removing an observed fragment under a creation context is reported once", Reported.GetCount(), 1);
		}
		AITEST_EQUAL("The dropped notification never runs the remove observer", FloatRemoveExecutions, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderCreationContextIsReported, "System.Mass.Observer.LockDiagnostics.RemoveUnderCreationContextIsReported");

struct FDestroyUnderCreationContextIsReported : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
			EntityManager->DestroyEntity(Entity);

			AITEST_EQUAL("Destroying an entity with observed fragments under a creation context is reported once", Reported.GetCount(), 1);
		}
		AITEST_FALSE("The entity is gone", EntityManager->IsEntityValid(Entity));
		AITEST_EQUAL("The dropped notification never runs the remove observer", FloatRemoveExecutions, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDestroyUnderCreationContextIsReported, "System.Mass.Observer.LockDiagnostics.DestroyUnderCreationContextIsReported");

struct FUnobservedRemoveUnderLockIsSilent : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(BoolsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Bool::StaticStruct());
		}
		AITEST_EQUAL("Removing a fragment nobody observes is not reported", Reported.GetCount(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUnobservedRemoveUnderLockIsSilent, "System.Mass.Observer.LockDiagnostics.UnobservedRemoveUnderLockIsSilent");

/** The overlap is taken against the Remove observers alone, not the union of every operation's observers. */
struct FRemoveOfAnAddOnlyObservedTypeUnderLockIsSilent : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsIntsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Int::StaticStruct());
		}
		AITEST_EQUAL("Removing a fragment observed for Add only is not reported", Reported.GetCount(), 0);
		AITEST_EQUAL("The Add observer of the removed type never runs", IntAddExecutions, 0);
		AITEST_EQUAL("The Float remove observer never runs", FloatRemoveExecutions, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveOfAnAddOnlyObservedTypeUnderLockIsSilent, "System.Mass.Observer.LockDiagnostics.RemoveOfAnAddOnlyObservedTypeUnderLockIsSilent");

/** The added type is observed for Add, so only the operation gate keeps the diagnostic quiet; the buffered Add still replays at release. */
struct FAddUnderLockIsSilent : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("The add observer does not run while the lock is held", FloatAddExecutions, 0);
		}
		AITEST_EQUAL("An additive operation under a lock is not reported", Reported.GetCount(), 0);
		AITEST_EQUAL("The buffered Add replays once the lock is released", FloatAddExecutions, 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddUnderLockIsSilent, "System.Mass.Observer.LockDiagnostics.AddUnderLockIsSilent");

/**
 * The buffered regime drops an Add raised under a creation context for an entity the context is not creating, and the diagnostic covers removals only.
 * The immediate regime buffers and replays that Add instead, pinned by System.Mass.Observer.LockDelivery.BatchAddUnderCreationContextReplaysOnlyOutsideEntities.
 */
struct FAddUnderCreationContextIsSilent : FLockDiagnosticsTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
		}
		AITEST_EQUAL("An additive operation under a creation context is not reported", Reported.GetCount(), 0);
		AITEST_EQUAL("The buffered regime drops the Add, so its observer never runs", FloatAddExecutions, 0);
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(EntityManager->GetArchetypeForEntity(Entity));
		AITEST_TRUE("The fragment was added regardless", Composition.Contains(FTestFragment_Float::StaticStruct()));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddUnderCreationContextIsSilent, "System.Mass.Observer.LockDiagnostics.AddUnderCreationContextIsSilent");

} // namespace UE::Mass::Test::ObserverLockDiagnostics

UE_ENABLE_OPTIMIZATION_SHIP
