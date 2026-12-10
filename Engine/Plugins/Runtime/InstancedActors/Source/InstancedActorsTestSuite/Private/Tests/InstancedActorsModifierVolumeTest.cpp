// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsModifierVolume.h"
#include "InstancedActorsModifierVolumeComponent.h"
#include "InstancedActorsModifierVolumeTestTypes.h"
#include "InstancedActorsSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Subsystems/SubsystemCollection.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::ModifierVolumes
{
	/**
	 * A game world whose actors are spawned before InitWorld, the order a PIE world duplicated from the editor world has: placed volumes
	 * and managers already exist, with unregistered components and no BeginPlay, when UInstancedActorsSubsystem::Initialize runs.
	 * FTestWorldWrapper::CreateTestWorld runs InitWorld inside UWorld::CreateWorld, so nothing spawned through it sees that order.
	 */
	struct FPreInitTestWorldWrapper : public FTestWorldWrapper
	{
		virtual bool CreateTestWorld(EWorldType::Type WorldType) override
		{
			if (TestWorld != nullptr)
			{
				ReportFailure(TEXT("TestWorld already exists in CreateTestWorld!"));
				return false;
			}
			if (WorldType != EWorldType::Game)
			{
				ReportFailure(TEXT("FPreInitTestWorldWrapper supports game worlds only"));
				return false;
			}

			UGameInstance* TestGameInstance = NewObject<UGameInstance>(GEngine);
			TestWorld = UWorld::CreateWorld(WorldType, /*bInformEngineOfWorld*/false, NAME_None, /*InWorldPackage*/nullptr, /*bAddToRoot*/false
				, /*InShaderPlatform (default)*/SP_NumPlatforms, /*InIVS*/nullptr, /*bInSkipInitWorld*/true);
			if (!TestWorld)
			{
				ReportFailure(TEXT("Failed to create world in CreateTestWorld"));
				return false;
			}

			// Will be ticked manually
			TestWorld->SetShouldTick(false);
			TestWorld->AddToRoot();

			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(WorldType);
			WorldContext.OwningGameInstance = TestGameInstance;
			TestWorld->SetGameInstance(TestGameInstance);
			WorldContext.SetCurrentWorld(TestWorld);
			TestGameInstance->Init();
			return true;
		}

		/** The part of UWorld::CreateWorld that CreateTestWorld skipped: world subsystems come up, then the spawned actors' components register. */
		bool InitializeTestWorld()
		{
			if (TestWorld == nullptr)
			{
				ReportFailure(TEXT("TestWorld does not exist in InitializeTestWorld!"));
				return false;
			}
			TestWorld->InitWorld(UWorld::InitializationValues()
				.CreatePhysicsScene(true)
				.ShouldSimulatePhysics(false)
				.EnableTraceCollision(true)
				.CreateNavigation(false)
				.CreateAISystem(false));
			TestWorld->UpdateWorldComponents(/*bRerunConstructionScripts*/true, /*bCurrentLevelOnly*/false);
			return true;
		}
	};

	struct FModifierVolumeTestBase : public FAITestBase
	{
		FPreInitTestWorldWrapper WorldWrapper;
		FTestConsoleVariable DeferSpawnEntities;

		FModifierVolumeTestBase()
			: DeferSpawnEntities(TEXT("IA.DeferSpawnEntities"))
		{
		}

		virtual bool SetUp() override
		{
			// the test drives no subsystem tick, so managers spawn entities and run pre-spawn modifiers inside registration
			DeferSpawnEntities.Set(TEXT("0"));
			return WorldWrapper.CreateTestWorld(EWorldType::Game) && !WorldWrapper.HasFailed();
		}

		virtual void TearDown() override
		{
			if (WorldWrapper.GetTestWorld() != nullptr)
			{
				WorldWrapper.DestroyTestWorld(/*bForceGarbageCollect*/true);
			}
			WorldWrapper.ForwardErrorMessages(&GetTestRunner());
			FAITestBase::TearDown();
		}

		UWorld& GetTestWorld() const
		{
			return *WorldWrapper.GetTestWorld();
		}

		UInstancedActorsSubsystem* GetSubsystem() const
		{
			return GetTestWorld().GetSubsystem<UInstancedActorsSubsystem>();
		}

		/** A manager at Location holding one instance of the test mesh actor at Location. Only valid before the world begins play. */
		AInstancedActorsManager* SpawnManagerWithInstance(const FVector& Location)
		{
			AInstancedActorsManager* Manager = GetTestWorld().SpawnActor<AInstancedActorsManager>(Location, FRotator::ZeroRotator);
			if (Manager == nullptr)
			{
				return nullptr;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(
				AInstancedActorsModifierVolumeTestMeshActor::StaticClass(), FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			InstanceData.AddInstance(FTransform(Location), /*bWorldSpace*/true);
			// sets the runtime-built data up the way PostLoad sets up loaded data
			InstanceData.SetupLoadedInstances();
			return Manager;
		}

		/**
		 * A removal volume with a sphere of Radius at Location, shaped before its component registers so its bounds are right from the
		 * first registration.
		 */
		AInstancedActorsRemovalModifierVolume* SpawnRemovalVolume(const FVector& Location, const float Radius)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.bDeferConstruction = true;
			const FTransform SpawnTransform(Location);
			AInstancedActorsRemovalModifierVolume* Volume = GetTestWorld().SpawnActor<AInstancedActorsRemovalModifierVolume>(
				AInstancedActorsRemovalModifierVolume::StaticClass(), SpawnTransform, SpawnParameters);
			if (Volume == nullptr)
			{
				return nullptr;
			}
			UInstancedActorsModifierVolumeComponent* Component = Volume->GetModifierVolumeComponent();
			Component->Shape = EInstancedActorsVolumeShape::Sphere;
			Component->Radius = Radius;
			Volume->FinishSpawning(SpawnTransform);
			return Volume;
		}

		bool InitializeAndBeginPlay()
		{
			return WorldWrapper.InitializeTestWorld() && WorldWrapper.BeginPlayInTestWorld() && !WorldWrapper.HasFailed();
		}
	};

	/**
	 * A volume and a manager placed before InitWorld end up with one subsystem slot, taken in BeginPlay rather than in the subsystem's
	 * Initialize, the manager holding the volume and the enclosed instance removed.
	 */
	struct FPlacedVolumeRegistersOnce : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			// the volume first, so its BeginPlay precedes the manager's and the manager finds it through ForEachModifierVolume
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_EQUAL("Instances before play", Manager->GetNumValidInstances(), 1);

			AITEST_TRUE("World initialized", WorldWrapper.InitializeTestWorld() && !WorldWrapper.HasFailed());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			AITEST_EQUAL("Registered volume slots before BeginPlay", Subsystem->GetNumRegisteredModifierVolumes(), 0);

			AITEST_TRUE("World begun play", WorldWrapper.BeginPlayInTestWorld() && !WorldWrapper.HasFailed());
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_EQUAL("Registered volume slots", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Component registered with the world's subsystem", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));
			AITEST_EQUAL("Enclosed instance removed", Manager->GetNumValidInstances(), 0);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FPlacedVolumeRegistersOnce, "System.Mass.InstancedActors.ModifierVolumes.PlacedVolumeRegistersOnce")

	/** A volume spawned into a playing world registers from its BeginPlay alone. */
	struct FRuntimeSpawnedVolumeRegistersOnce : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			AITEST_EQUAL("Registered volume slots before the spawn", Subsystem->GetNumRegisteredModifierVolumes(), 0);

			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AITEST_NOT_NULL("Volume", Volume);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_EQUAL("Registered volume slots", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Component registered with the world's subsystem", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FRuntimeSpawnedVolumeRegistersOnce, "System.Mass.InstancedActors.ModifierVolumes.RuntimeSpawnedVolumeRegistersOnce")

	/** Destroying a volume releases its slot and its manager registrations; a replacement takes a slot of its own. */
	struct FDestroyedVolumeReleasesSlot : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_EQUAL("Registered volume slots", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));

			AITEST_TRUE("Volume destroyed", GetTestWorld().DestroyActor(Volume));
			AITEST_EQUAL("Registered volume slots after destruction", Subsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_FALSE("Manager released the volume", Manager->HasModifierVolume(Component));
			AITEST_FALSE("Handle cleared", Component.GetModifierVolumeHandle().IsValid());

			AInstancedActorsRemovalModifierVolume* Replacement = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AITEST_NOT_NULL("Replacement volume", Replacement);
			AITEST_EQUAL("Registered volume slots after the respawn", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Manager holds the replacement", Manager->HasModifierVolume(*Replacement->GetModifierVolumeComponent()));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FDestroyedVolumeReleasesSlot, "System.Mass.InstancedActors.ModifierVolumes.DestroyedVolumeReleasesSlot")

	/**
	 * Adds UInstancedActorsTestSubclassSubsystem to the test world for the guard's lifetime through the external activation API, the way a
	 * Game Feature adds a subsystem class to live worlds; the destructor deactivates it and clears AllowedWorld, so an early AITEST return
	 * leaves no instance behind. Never cycles UInstancedActorsSubsystem itself: deactivating a class removes its derived instances in every
	 * world, the editor world's Game Feature subclasses included, and reactivating the base does not bring them back.
	 */
	struct FScopedSubclassSubsystem
	{
		explicit FScopedSubclassSubsystem(UWorld& World)
		{
			UInstancedActorsTestSubclassSubsystem::AllowedWorld = &World;
			Activate();
		}

		~FScopedSubclassSubsystem()
		{
			Deactivate();
			UInstancedActorsTestSubclassSubsystem::AllowedWorld.Reset();
		}

		void Activate()
		{
			FSubsystemCollectionBase::ActivateExternalSubsystem(UInstancedActorsTestSubclassSubsystem::StaticClass());
		}

		void Deactivate()
		{
			FSubsystemCollectionBase::DeactivateExternalSubsystem(UInstancedActorsTestSubclassSubsystem::StaticClass());
		}
	};

	/**
	 * A subclass subsystem joining a world that already holds the base one takes over the volume and the manager: the volume migrates in
	 * the subclass's Initialize pre-collection, before the managers do, so the migrated manager finds it in the subclass's grid; the volume's
	 * EndPlay then releases the subclass's slot, not the base's.
	 */
	struct FCoexistingSubsystemTakesOverVolume : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			// spawning entities inside the subclass's Initialize would create the exemplar world, and a new world's subsystem collection
			// joins the list ActivateExternalSubsystem is iterating
			DeferSpawnEntities.Set(TEXT("1"));

			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* BaseSubsystem = GetSubsystem();
			AITEST_NOT_NULL("Base subsystem", BaseSubsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_TRUE("Component registered with the base subsystem", Component.IsRegisteredWithSubsystem(BaseSubsystem));
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));

			FScopedSubclassSubsystem SubclassScope(GetTestWorld());
			UInstancedActorsSubsystem* SubclassSubsystem = GetTestWorld().GetSubsystem<UInstancedActorsTestSubclassSubsystem>();
			AITEST_NOT_NULL("Subclass subsystem", SubclassSubsystem);
			AITEST_TRUE("Base subsystem still in the world", GetSubsystem() == BaseSubsystem);
			AITEST_TRUE("Component registered with the subclass subsystem", Component.IsRegisteredWithSubsystem(SubclassSubsystem));
			AITEST_FALSE("Component no longer registered with the base subsystem", Component.IsRegisteredWithSubsystem(BaseSubsystem));
			AITEST_EQUAL("Registered volume slots on the base subsystem", BaseSubsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_EQUAL("Registered volume slots on the subclass subsystem", SubclassSubsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Manager migrated to the subclass subsystem", Manager->GetInstancedActorSubsystem() == SubclassSubsystem);
			AITEST_TRUE("Migrated manager holds the volume", Manager->HasModifierVolume(Component));

			AITEST_TRUE("Volume destroyed", GetTestWorld().DestroyActor(Volume));
			AITEST_EQUAL("Base subsystem slots after destruction", BaseSubsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_EQUAL("Subclass subsystem slots after destruction", SubclassSubsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_FALSE("Manager released the volume", Manager->HasModifierVolume(Component));
			AITEST_FALSE("Handle cleared", Component.GetModifierVolumeHandle().IsValid());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FCoexistingSubsystemTakesOverVolume, "System.Mass.InstancedActors.ModifierVolumes.CoexistingSubsystemTakesOverVolume")

	/**
	 * The subsystem holding the volume is removed and re-added while the volume and manager live, the Game Feature deactivation and
	 * activation cycle and the one path where Deinitialize precedes the volume's EndPlay: Deinitialize detaches the volume, nothing
	 * re-registers it with the base subsystem still in the world, and the replacement's Initialize pre-collection registers it once.
	 */
	struct FSubsystemCycleReregistersOnce : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			// see CoexistingSubsystemTakesOverVolume
			DeferSpawnEntities.Set(TEXT("1"));

			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* BaseSubsystem = GetSubsystem();
			AITEST_NOT_NULL("Base subsystem", BaseSubsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();

			FScopedSubclassSubsystem SubclassScope(GetTestWorld());
			const TWeakObjectPtr<UInstancedActorsSubsystem> OriginalSubsystem = GetTestWorld().GetSubsystem<UInstancedActorsTestSubclassSubsystem>();
			AITEST_TRUE("Subclass subsystem", OriginalSubsystem.IsValid());
			AITEST_TRUE("Component registered with the subclass subsystem", Component.IsRegisteredWithSubsystem(OriginalSubsystem.Get()));
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));

			SubclassScope.Deactivate();
			AITEST_NULL("Subclass subsystem removed from the world", GetTestWorld().GetSubsystem<UInstancedActorsTestSubclassSubsystem>());
			AITEST_FALSE("Handle cleared by the detach", Component.GetModifierVolumeHandle().IsValid());
			AITEST_NULL("No registered subsystem after the detach", Component.GetRegisteredSubsystem());
			AITEST_FALSE("Manager released the volume", Manager->HasModifierVolume(Component));
			AITEST_NULL("Manager released by the detach", Manager->GetInstancedActorSubsystem());
			AITEST_EQUAL("No re-registration with the base subsystem", BaseSubsystem->GetNumRegisteredModifierVolumes(), 0);

			SubclassScope.Activate();
			UInstancedActorsSubsystem* Replacement = GetTestWorld().GetSubsystem<UInstancedActorsTestSubclassSubsystem>();
			AITEST_NOT_NULL("Replacement subsystem", Replacement);
			AITEST_TRUE("Replacement is a new object", Replacement != OriginalSubsystem.Get());
			AITEST_EQUAL("Registered volume slots on the replacement", Replacement->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Component registered with the replacement", Component.IsRegisteredWithSubsystem(Replacement));
			AITEST_TRUE("Manager holds the volume again", Manager->HasModifierVolume(Component));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSubsystemCycleReregistersOnce, "System.Mass.InstancedActors.ModifierVolumes.SubsystemCycleReregistersOnce")

	/**
	 * World teardown routes the volume's and the manager's EndPlay while the subsystem is live, and both unregister there; the subsystem's
	 * Deinitialize in DestroyTestWorld then finds nothing to detach.
	 */
	struct FTeardownEndPlayPrecedesDeinitialize : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			// BeginPlayInTestWorld sets the game mode; UWorld::EndPlay returns without routing EndPlay in a world that never began play
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_TRUE("Component registered", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_TRUE("Manager registered", Manager->GetInstancedActorSubsystem() == Subsystem);

			AITEST_TRUE("World ended play", WorldWrapper.EndPlayInTestWorld());
			AITEST_TRUE("Subsystem outlives EndPlay", GetSubsystem() == Subsystem);
			AITEST_EQUAL("Registered volume slots after EndPlay", Subsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_FALSE("Handle cleared by EndPlay", Component.GetModifierVolumeHandle().IsValid());
			AITEST_NULL("No registered subsystem after EndPlay", Component.GetRegisteredSubsystem());
			AITEST_NULL("Manager unregistered by EndPlay", Manager->GetInstancedActorSubsystem());
			AITEST_FALSE("Manager handle cleared by EndPlay", Manager->GetManagerHandle().IsValid());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FTeardownEndPlayPrecedesDeinitialize, "System.Mass.InstancedActors.ModifierVolumes.TeardownEndPlayPrecedesDeinitialize")

	/** A second registration with the same subsystem is a no-op, and the registration is bound to one subsystem object. */
	struct FDoubleRegistrationIgnored : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			const FInstancedActorsModifierVolumeHandle Handle = Component.GetModifierVolumeHandle();
			AITEST_TRUE("Handle valid after BeginPlay", Handle.IsValid());

			// no ensure, no second slot, the handle stays
			AITEST_TRUE("Second registration reports registered", Component.TryRegisterWithSubsystem(Subsystem));
			AITEST_TRUE("Handle unchanged", Component.GetModifierVolumeHandle() == Handle);
			AITEST_EQUAL("Registered volume slots", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Still registered", Component.IsRegisteredWithSubsystem(Subsystem));

			// a second subsystem object proves the registration compares subsystem identity, not handle validity
			UInstancedActorsSubsystem* OtherSubsystem = NewObject<UInstancedActorsSubsystem>(GetTransientPackage());
			AITEST_FALSE("Not registered with another subsystem object", Component.IsRegisteredWithSubsystem(OtherSubsystem));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FDoubleRegistrationIgnored, "System.Mass.InstancedActors.ModifierVolumes.DoubleRegistrationIgnored")

	/**
	 * TryRegisterWithSubsystem with a different initialized subsystem of the same world moves the registration: the old subsystem and its
	 * managers release the volume, the new one holds it; an uninitialized subsystem is ignored.
	 */
	struct FRegistrationMigratesToAnotherSubsystem : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized", WorldWrapper.InitializeTestWorld() && !WorldWrapper.HasFailed());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);

			// the subclass joins before BeginPlay, so its Initialize pre-collection skips the volume and the manager, which then register with
			// the configured base subsystem in their BeginPlay
			FScopedSubclassSubsystem SubclassScope(GetTestWorld());
			UInstancedActorsSubsystem* SubclassSubsystem = GetTestWorld().GetSubsystem<UInstancedActorsTestSubclassSubsystem>();
			AITEST_NOT_NULL("Subclass subsystem", SubclassSubsystem);
			AITEST_TRUE("World begun play", WorldWrapper.BeginPlayInTestWorld() && !WorldWrapper.HasFailed());
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_TRUE("Component registered with the base subsystem", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_EQUAL("Registered volume slots on the subclass subsystem before the migration", SubclassSubsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_TRUE("Manager holds the volume", Manager->HasModifierVolume(Component));

			// an uninitialized subsystem object is refused with a Warning: nothing detaches, nothing registers
			UInstancedActorsSubsystem* UninitializedSubsystem = NewObject<UInstancedActorsSubsystem>(GetTransientPackage());
			GetTestRunner().AddExpectedMessage(TEXT("which is not initialized; ignored"), ELogVerbosity::Warning
				, EAutomationExpectedMessageFlags::Contains, 1);
			AITEST_FALSE("Uninitialized subsystem refused", Component.TryRegisterWithSubsystem(UninitializedSubsystem));
			AITEST_TRUE("Still registered with the world's subsystem", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_EQUAL("Uninitialized subsystem took no slot", UninitializedSubsystem->GetNumRegisteredModifierVolumes(), 0);

			AITEST_TRUE("Migrated to the subclass subsystem", Component.TryRegisterWithSubsystem(SubclassSubsystem));
			AITEST_EQUAL("Registered volume slots on the old subsystem", Subsystem->GetNumRegisteredModifierVolumes(), 0);
			AITEST_FALSE("Manager released the volume", Manager->HasModifierVolume(Component));
			AITEST_EQUAL("Registered volume slots on the new subsystem", SubclassSubsystem->GetNumRegisteredModifierVolumes(), 1);
			AITEST_TRUE("Registered with the new subsystem", Component.IsRegisteredWithSubsystem(SubclassSubsystem));
			AITEST_TRUE("Repeat reports registered", Component.TryRegisterWithSubsystem(SubclassSubsystem));
			AITEST_EQUAL("Registered volume slots on the new subsystem after a repeat", SubclassSubsystem->GetNumRegisteredModifierVolumes(), 1);

			SubclassScope.Deactivate();
			AITEST_FALSE("Handle cleared by the subclass subsystem's Deinitialize", Component.GetModifierVolumeHandle().IsValid());
			AITEST_NULL("No registered subsystem after the deactivation", Component.GetRegisteredSubsystem());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FRegistrationMigratesToAnotherSubsystem
		, "System.Mass.InstancedActors.ModifierVolumes.RegistrationMigratesToAnotherSubsystem")

	/** A second game world whose subsystem is initialized. The test calls Destroy before its assertions. */
	struct FOtherInitializedWorld
	{
		FOtherInitializedWorld()
		{
			bCreated = Wrapper.CreateTestWorld(EWorldType::Game) && Wrapper.InitializeTestWorld();
			UWorld* World = Wrapper.GetTestWorld();
			Subsystem = (bCreated && World != nullptr) ? World->GetSubsystem<UInstancedActorsSubsystem>() : nullptr;
		}

		~FOtherInitializedWorld()
		{
			if (Wrapper.GetTestWorld() != nullptr)
			{
				Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
			}
		}

		void Destroy(FAutomationTestBase& TestRunner)
		{
			if (Wrapper.GetTestWorld() != nullptr)
			{
				Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
			}
			Wrapper.ForwardErrorMessages(&TestRunner);
		}

		FPreInitTestWorldWrapper Wrapper;
		UInstancedActorsSubsystem* Subsystem = nullptr;
		bool bCreated = false;
	};

	/** A volume asked to register with another world's initialized subsystem refuses with a Warning and keeps its own registration. */
	struct FVolumeRefusesAnotherWorldsSubsystem : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsRemovalModifierVolume* Volume = SpawnRemovalVolume(FVector::ZeroVector, 300.f);
			AITEST_NOT_NULL("Volume", Volume);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			UInstancedActorsModifierVolumeComponent& Component = *Volume->GetModifierVolumeComponent();
			AITEST_TRUE("Component registered with the world's subsystem", Component.IsRegisteredWithSubsystem(Subsystem));

			// observed into locals: the other world is torn down before the assertions
			FOtherInitializedWorld Other;
			bool bRefused = false;
			int32 OtherSlots = INDEX_NONE;
			if (Other.Subsystem)
			{
				GetTestRunner().AddExpectedMessage(TEXT("which belongs to another world; ignored"), ELogVerbosity::Warning
					, EAutomationExpectedMessageFlags::Contains, 1);
				bRefused = !Component.TryRegisterWithSubsystem(Other.Subsystem);
				OtherSlots = Other.Subsystem->GetNumRegisteredModifierVolumes();
			}
			Other.Destroy(GetTestRunner());

			AITEST_TRUE("Other world created", Other.bCreated);
			AITEST_NOT_NULL("Other subsystem", Other.Subsystem);
			AITEST_TRUE("Other world's subsystem refused", bRefused);
			AITEST_EQUAL("Other world's subsystem took no slot", OtherSlots, 0);
			AITEST_TRUE("Still registered with the world's subsystem", Component.IsRegisteredWithSubsystem(Subsystem));
			AITEST_EQUAL("Registered volume slots on the world's subsystem", Subsystem->GetNumRegisteredModifierVolumes(), 1);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FVolumeRefusesAnotherWorldsSubsystem, "System.Mass.InstancedActors.ModifierVolumes.VolumeRefusesAnotherWorldsSubsystem")

	/** A manager is not eligible for another world's initialized subsystem, and asked to register with one refuses with a Warning. */
	struct FManagerRefusesAnotherWorldsSubsystem : public FModifierVolumeTestBase
	{
		virtual bool InstantTest() override
		{
			AInstancedActorsManager* Manager = SpawnManagerWithInstance(FVector::ZeroVector);
			AITEST_NOT_NULL("Manager", Manager);
			AITEST_TRUE("World initialized and begun play", InitializeAndBeginPlay());
			UInstancedActorsSubsystem* Subsystem = GetSubsystem();
			AITEST_NOT_NULL("Subsystem", Subsystem);
			AITEST_TRUE("Manager registered with the world's subsystem", Manager->GetInstancedActorSubsystem() == Subsystem);
			const FInstancedActorsManagerHandle Handle = Manager->GetManagerHandle();

			// observed into locals: the other world is torn down before the assertions
			FOtherInitializedWorld Other;
			bool bEligible = true;
			bool bStayed = false;
			if (Other.Subsystem)
			{
				bEligible = Manager->CanRegisterWithSubsystem(*Other.Subsystem);
				GetTestRunner().AddExpectedMessage(TEXT("which belongs to another world; ignored"), ELogVerbosity::Warning
					, EAutomationExpectedMessageFlags::Contains, 1);
				Manager->TryRegisterWithSubsystem(Other.Subsystem);
				bStayed = Manager->GetInstancedActorSubsystem() == Subsystem;
			}
			Other.Destroy(GetTestRunner());

			AITEST_TRUE("Other world created", Other.bCreated);
			AITEST_NOT_NULL("Other subsystem", Other.Subsystem);
			AITEST_FALSE("Other world's subsystem not eligible", bEligible);
			AITEST_TRUE("Manager stays with the world's subsystem", bStayed);
			AITEST_TRUE("Manager handle unchanged", Manager->GetManagerHandle() == Handle);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FManagerRefusesAnotherWorldsSubsystem, "System.Mass.InstancedActors.ModifierVolumes.ManagerRefusesAnotherWorldsSubsystem")

} // namespace UE::InstancedActorsTestSuite::ModifierVolumes

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
