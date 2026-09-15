// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::ObserverLockDiagnostics
{
// Remove-type observers are only useful before the data leaves the entity.
// A Remove or Destroy notification raised while observers are locked is buffered past the removal (or dropped under a creation context),
// so the observers registered for the affected types never see the data.
// These tests pin the diagnostic FMassObserverManager raises for that case,
// and its silence when the removed types are not observed or the operation is additive.

using FDiagnosticCounter = UE::Mass::Testing::FObserverLockDiagnosticCounter;
/** These specs pin the buffered and dropped regimes mass.observers.DeliverRemovalsUnderLock replaces, so the variable is forced off before each lock is taken. */
using FScopedDeliverRemovalsOff = UE::Mass::Testing::FScopedDeliverRemovalsUnderLock;

struct FRemoveObserverBase : FEntityTestBase
{
	UMassTestProcessorBase* RemoveObserver = nullptr;
	TArray<FMassEntityHandle> ObservedEntities;
	TUniquePtr<FScopedDeliverRemovalsOff> DeliverRemovalsOff;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp() == false)
		{
			return false;
		}
		DeliverRemovalsOff = MakeUnique<FScopedDeliverRemovalsOff>(/*bEnable=*/false);

		RemoveObserver = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		RemoveObserver->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		RemoveObserver->ForEachEntityChunkExecutionFunction = [ObservedEntitiesPtr = &ObservedEntities](FMassExecutionContext& Context)
			{
				ObservedEntitiesPtr->Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::Remove, RemoveObserver);

		return true;
	}

};

struct FRemoveUnderLockIsReported : FRemoveObserverBase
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
			AITEST_EQUAL("The remove observer does not run while the lock is held", ObservedEntities.Num(), 0);
		}
		// what the diagnostic warns about: the buffered replay runs after the move, so a query requiring the removed fragment matches nothing
		AITEST_EQUAL("The remove observer never sees the entity", ObservedEntities.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderLockIsReported, "System.Mass.Observer.LockDiagnostics.RemoveUnderLockIsReported");

struct FDestroyUnderLockIsReported : FRemoveObserverBase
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
			AITEST_EQUAL("The remove observer does not run while the lock is held", ObservedEntities.Num(), 0);
		}
		AITEST_FALSE("The entity is gone", EntityManager->IsEntityValid(Entity));
		AITEST_EQUAL("The remove observer never sees the entity", ObservedEntities.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDestroyUnderLockIsReported, "System.Mass.Observer.LockDiagnostics.DestroyUnderLockIsReported");

struct FRemoveUnderCreationContextIsReported : FRemoveObserverBase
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
		AITEST_EQUAL("The dropped notification never reaches the remove observer", ObservedEntities.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderCreationContextIsReported, "System.Mass.Observer.LockDiagnostics.RemoveUnderCreationContextIsReported");

struct FUnobservedRemoveUnderLockIsSilent : FRemoveObserverBase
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
		AITEST_EQUAL("Removing a fragment nobody observes is not reported", Reported.GetCount(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUnobservedRemoveUnderLockIsSilent, "System.Mass.Observer.LockDiagnostics.UnobservedRemoveUnderLockIsSilent");

struct FAddUnderLockIsSilent : FRemoveObserverBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
		}
		AITEST_EQUAL("An additive operation under a lock is not reported", Reported.GetCount(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddUnderLockIsSilent, "System.Mass.Observer.LockDiagnostics.AddUnderLockIsSilent");

} // namespace UE::Mass::Test::ObserverLockDiagnostics

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
