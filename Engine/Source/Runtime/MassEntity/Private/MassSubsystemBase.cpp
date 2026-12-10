// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassSubsystemBase.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "Mass/EntityManager.h"
#include "Mass/TestableEnsures.h"
#include "MassEntitySubsystem.h"
#include "AutoRTFM.h"
#include "Containers/Set.h"
#include "MassLogging.h"
#include "UObject/ObjectKey.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassSubsystemBase)

namespace UE::Mass
{
	namespace Subsystems
	{
		void RegisterSubsystemType(TSharedRef<FMassEntityManager> EntityManager, TSubclassOf<USubsystem> SubsystemClass, FSystemTypeTraits&& Traits)
		{
			EntityManager->GetTypeManager().RegisterType(SubsystemClass, MoveTemp(Traits));
		}

		void RegisterSubsystemType(FSubsystemCollectionBase& Collection, TSubclassOf<USubsystem> SubsystemClass, FSystemTypeTraits&& Traits)
		{
			if (UMassEntitySubsystem* EntitySubsystem = Collection.InitializeDependency<UMassEntitySubsystem>())
			{
				RegisterSubsystemType(EntitySubsystem->GetMutableEntityManager().AsShared(), SubsystemClass, MoveTemp(Traits));
			}
		}

		void RegisterSubsystemType(FSubsystemCollectionBase& Collection, TSubclassOf<USubsystem> SubsystemClass)
		{
			if (UMassEntitySubsystem* EntitySubsystem = Collection.InitializeDependency<UMassEntitySubsystem>())
			{
				FSystemTypeTraits Traits = FSystemTypeTraits::Make(SubsystemClass);
				RegisterSubsystemType(EntitySubsystem->GetMutableEntityManager().AsShared(), SubsystemClass, MoveTemp(Traits));
			}
		}
	} // namespace UE::Mass::Subsystem

	namespace Private
	{
		bool bRuntimeSubsystemsEnabled = true;
		bool bOnDemandCoreInPreviewWorlds = true;

		namespace
		{
			FAutoConsoleVariableRef AnonymousCVars[] =
			{
				{ TEXT("mass.RuntimeSubsystemsEnabled")
				, bRuntimeSubsystemsEnabled
				, TEXT("true by default, setting to false will prevent auto-creation of game-time Mass-related subsystems. Needs to be set before world loading.")
				, ECVF_Default }
				, { TEXT("Mass.OnDemandCoreInPreviewWorlds")
				, bOnDemandCoreInPreviewWorlds
				, TEXT("true by default, an editor preview world creates its Mass core subsystems on request, for its first content, instead of with the world."
					" Set it to false to create them with the world. Startup only.")
				, ECVF_ReadOnly }
			};
		}

		/**
		 * The worlds whose Mass core was requested, read by ShouldCreateSubsystem.
		 * Game thread only.
		 */
		TSet<FObjectKey> CoreRequestedWorlds;

		/** Whether the given world's type waits for a core request that nothing recorded yet. */
		bool IsWaitingWorldUnrequested(const UWorld& World)
		{
			if (!UMassSubsystemBase::DoesCoreWaitForRequest(World.WorldType))
			{
				return false;
			}
			// Past the type test, so only a waiting world pays for the check.
			check(IsInGameThread());
			return !CoreRequestedWorlds.Contains(FObjectKey(&World));
		}

		/** The body of UMassSubsystemBase::RequestCoreForWorld for a world whose type waits, run outside any transaction. */
		bool RequestCoreOutsideTransaction(TNotNull<UWorld*> InWorld, TNotNull<UClass*> InCoreEntryClass)
		{
			UWorld* World = InWorld;
			UClass* CoreEntryClass = InCoreEntryClass;
			// A call off the game thread is refused below, before any lookup, since a lookup can write the collection's subsystem array cache.
			const bool bIsOnGameThread = IsInGameThread();
			if (bIsOnGameThread && World->GetSubsystemBase(CoreEntryClass) != nullptr)
			{
				ensureMsgf(CoreRequestedWorlds.Contains(FObjectKey(World))
					, TEXT("%hs: %s was created in world %s before any request, so its ShouldCreateSubsystem does not ask IsCoreCreationAllowed")
					, __FUNCTION__, *CoreEntryClass->GetName(), *World->GetName());
				return true;
			}
			if (!UMassSubsystemBase::AreRuntimeMassSubsystemsAllowed(World))
			{
				return false;
			}

			// The engine adds subsystems only to a world that is not tearing down.
			// A world is refused as well until InitWorld has marked it initialized.
			const bool bIsWorldReady = World->IsInitialized() && !World->bIsTearingDown && !World->IsBeingCleanedUp();
			const bool bCanAddSubsystems = bIsOnGameThread && bIsWorldReady;
			if (!testableEnsureMsgf(bCanAddSubsystems
				, "%hs: world %ls cannot take its Mass core now (game thread: %d, initialized: %d, tearing down: %d, cleaning up: %d)"
				, __FUNCTION__, *World->GetName(), bIsOnGameThread, World->IsInitialized(), World->bIsTearingDown, World->IsBeingCleanedUp()))
			{
				UE_LOGF(LogMass, Warning, "Mass core request refused for world %ls (entry class %ls)", *World->GetPathName(), *CoreEntryClass->GetName());
				return false;
			}

			for (TSet<FObjectKey>::TIterator It = CoreRequestedWorlds.CreateIterator(); It; ++It)
			{
				if (It->ResolveObjectPtr() == nullptr)
				{
					It.RemoveCurrent();
				}
			}
			const FObjectKey WorldKey(World);
			CoreRequestedWorlds.Add(WorldKey);

			// Visits every live subsystem collection, as a module load does.
			// A world that lacks the class and accepts it in ShouldCreateSubsystem gets it too, and the other waiting worlds refuse it.
			// The entry class has to ask IsCoreCreationAllowed there.
			FSubsystemCollectionBase::ActivateExternalSubsystem(CoreEntryClass);

			// A collection that is already adding a subsystem only queues the entry class, and the first lookup of the class creates it.
			const UWorldSubsystem* EntryInstance = World->GetSubsystemBase(CoreEntryClass);
			const UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();

			const bool bHostsEntryInstance = EntryInstance != nullptr;
			const bool bHostsCore = bHostsEntryInstance && EntitySubsystem != nullptr;
			if (!bHostsEntryInstance)
			{
				// Nothing was created, so the next request starts over.
				CoreRequestedWorlds.Remove(WorldKey);
			}

			ensureMsgf(bHostsCore, TEXT("%hs: the Mass core of world %s is incomplete after activating %s"), __FUNCTION__, *World->GetName(), *CoreEntryClass->GetName());
			// A world past its own PostInitialize pass runs PostInitialize on the subsystems it is given late, once the outermost add is done.
			// That is before the activation returns, unless the request comes from the Initialize of a subsystem the world is adding.
			// A core created before the end of the world's pass gets its PostInitialize from the pass.
			const bool bIsPostInitialized = bHostsCore && EntryInstance->HasCalledPostInitialize() && EntitySubsystem->HasCalledPostInitialize();
			const TCHAR* Outcome = TEXT("not created");
			if (bIsPostInitialized)
			{
				Outcome = TEXT("created");
			}
			else if (bHostsCore)
			{
				Outcome = TEXT("created, its PostInitialize still to come from the world");
			}
			else if (bHostsEntryInstance)
			{
				Outcome = TEXT("incomplete");
			}
			UE_LOGF(LogMass, Log, "Mass core requested for world %ls (entry class %ls): %ls", *World->GetPathName(), *CoreEntryClass->GetName(), Outcome);
			return bHostsEntryInstance;
		}
	} // namespace UE::Mass::Private
} // namespace UE::Mass

//-----------------------------------------------------------------------------
// UMassSubsystemBase
//-----------------------------------------------------------------------------
bool UMassSubsystemBase::AreRuntimeMassSubsystemsAllowed(UObject* Outer)
{
	return UE::Mass::Private::bRuntimeSubsystemsEnabled;
}

bool UMassSubsystemBase::DoesCoreSupportWorldType(const EWorldType::Type WorldType)
{
	if (WorldType == EWorldType::Game || WorldType == EWorldType::Editor || WorldType == EWorldType::PIE)
	{
		return true;
	}

#if WITH_EDITOR
	// The editor preview worlds join in editor builds only.
	// Elsewhere UE::Mass::Utils::GetProcessorExecutionFlagsForWorld gives them the game flags, as it does a game preview world.
	// A world with the game flags instantiates every game observer processor.
	// Some of those look up subsystems a preview world does not have, without declaring them as requirements.
	// The other Mass subsystems stay out as well, since several depend on subsystems a preview world does not have (ZoneGraph, navigation).
	return WorldType == EWorldType::EditorPreview;
#else
	return false;
#endif // WITH_EDITOR
}

bool UMassSubsystemBase::DoesCoreWaitForRequest(const EWorldType::Type WorldType)
{
#if WITH_EDITOR
	return WorldType == EWorldType::EditorPreview && UE::Mass::Private::bOnDemandCoreInPreviewWorlds;
#else
	return false;
#endif // WITH_EDITOR
}

bool UMassSubsystemBase::IsCoreCreationAllowed(const UObject* Outer)
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World == nullptr || !UE::Mass::Private::IsWaitingWorldUnrequested(*World);
}

bool UMassSubsystemBase::IsCoreAwaitingRequest(const UWorld* World)
{
	// Ordered for a caller that asks often: every world but a waiting one stops at its type.
	return World != nullptr && UE::Mass::Private::bRuntimeSubsystemsEnabled && UE::Mass::Private::IsWaitingWorldUnrequested(*World);
}

bool UMassSubsystemBase::RequestCoreForWorld(const TNotNull<UWorld*> World, const TNotNull<UClass*> CoreEntryClass)
{
	// No lookup for a world whose type does not wait: a lookup made while a world populates creates the subsystem on the spot, out of order.
	if (!DoesCoreWaitForRequest(World->WorldType))
	{
		return false;
	}

	bool bHostsEntryInstance = false;
	// Open as a whole: the subsystems are meant to outlive a rollback of the transaction that brought the first content.
	// The lookups are in it too, because a lookup caches a subsystem array that the activation then appends to.
	UE_AUTORTFM_OPEN
	{
		bHostsEntryInstance = UE::Mass::Private::RequestCoreOutsideTransaction(World, CoreEntryClass);
	};
	return bHostsEntryInstance;
}

bool UMassSubsystemBase::ShouldCreateSubsystem(UObject* Outer) const
{
	return UMassSubsystemBase::AreRuntimeMassSubsystemsAllowed(Outer) && IsCoreCreationAllowed(Outer) && Super::ShouldCreateSubsystem(Outer);
}

void UMassSubsystemBase::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ensureMsgf(InitializationState.bInitializeCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bInitializeCalled = true;

	// register the given child class with default traits. Child-class can always override the traits data registered here.
	// Note that we're not performing the registration for UMassEntitySubsystem since that's the subsystem
	// we use to get access to the EntityManager instance in the first place. UMassEntitySubsystem has to perform the registration manually
	if (GetClass()->IsChildOf(UMassEntitySubsystem::StaticClass()) == false)
	{
		// register the given child class with default traits. Child-class can always override the traits data registered here.
		UE::Mass::Subsystems::RegisterSubsystemType(Collection, GetClass());
	}
}

void UMassSubsystemBase::PostInitialize()
{
	Super::PostInitialize();

	ensureMsgf(InitializationState.bPostInitializeCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bPostInitializeCalled = true;
}

void UMassSubsystemBase::Deinitialize()
{
	InitializationState = UE::Mass::Subsystems::FInitializationState();

	Super::Deinitialize();
}

void UMassSubsystemBase::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	ensureMsgf(InitializationState.bOnWorldBeginPlayCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bOnWorldBeginPlayCalled = true;
}

void UMassSubsystemBase::HandleLateCreation()
{
}

//-----------------------------------------------------------------------------
// UMassTickableSubsystemBase
//-----------------------------------------------------------------------------
bool UMassTickableSubsystemBase::ShouldCreateSubsystem(UObject* Outer) const
{
	return UMassSubsystemBase::AreRuntimeMassSubsystemsAllowed(Outer) && UMassSubsystemBase::IsCoreCreationAllowed(Outer) && Super::ShouldCreateSubsystem(Outer);
}

void UMassTickableSubsystemBase::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ensureMsgf(InitializationState.bInitializeCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bInitializeCalled = true;

	// register the given child class with default traits. Child-class can always override the traits data registered here.
	UE::Mass::Subsystems::RegisterSubsystemType(Collection, GetClass());
}

void UMassTickableSubsystemBase::PostInitialize()
{
	Super::PostInitialize();

	ensureMsgf(InitializationState.bPostInitializeCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bPostInitializeCalled = true;
}

void UMassTickableSubsystemBase::Deinitialize()
{
	InitializationState = UE::Mass::Subsystems::FInitializationState();

	Super::Deinitialize();
}

void UMassTickableSubsystemBase::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	ensureMsgf(InitializationState.bOnWorldBeginPlayCalled == false
		, TEXT("%hs called more than once: something other than the world's subsystem collection called it"), __FUNCTION__);
	InitializationState.bOnWorldBeginPlayCalled = true;
}

void UMassTickableSubsystemBase::HandleLateCreation()
{
}
