// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "NiagaraComponent.h"
#include "HAL/PlatformProcess.h"
#include "NiagaraSoloReasonEnum.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformTime.h"
#include "RenderingThread.h"
#include "NiagaraComponentPool.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraParameterCollection.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraSystemSimulation.h"
#include "NiagaraWorldManager.h"
#include "NiagaraRuntimeTestWorld.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraWorldManagerTestsLocal
{
	/** True if any live world manager still belongs to World. Compares pointers only, so World may already be freed. */
	bool HasManagerForWorld(const UWorld* World)
	{
		bool bFound = false;
		FNiagaraWorldManager::ForAllWorldManagers(
			[World, &bFound](FNiagaraWorldManager& WorldManager)
			{
				bFound |= WorldManager.GetWorld() == World;
			}
		);
		return bFound;
	}
}

/**
 * World manager lifecycle and per-world services, in a transient world. Nothing is activated, so the spec needs no
 * renderer. Catches: a world without a manager, a manager that outlives its world, world cleanup that leaves pooled
 * components alive or skips queued work, a crash when cleaning up collection entries that garbage collection nulled,
 * an object pool that does not reuse, and deferred callbacks that never run or run more than once.
 */
BEGIN_DEFINE_SPEC(FNiagaraWorldManagerSpec, "Niagara.Runtime.WorldManager",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraWorldManagerSpec)

void FNiagaraWorldManagerSpec::Define()
{
	using namespace NiagaraWorldManagerTestsLocal;
	using namespace UE::Niagara::RuntimeTest;

	Describe("Get", [this]()
	{
		It("returns a manager that owns the world and a component pool for every initialised world", [this]()
		{
			for (EWorldType::Type WorldType : { EWorldType::Game, EWorldType::EditorPreview })
			{
				FNiagaraRuntimeTestWorld TestWorld(WorldType, false);
				FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
				const FString WorldTypeName = WorldType == EWorldType::Game ? TEXT("Game") : TEXT("EditorPreview");
				if (TestNotNull(*FString::Printf(TEXT("A %s world has a world manager"), *WorldTypeName), WorldManager))
				{
					TestTrue(*FString::Printf(TEXT("The %s world manager belongs to its world"), *WorldTypeName), WorldManager->GetWorld() == TestWorld.GetWorld());
					TestNotNull(*FString::Printf(TEXT("The %s world manager has a component pool"), *WorldTypeName), WorldManager->GetComponentPool());
				}
			}
		});

		It("warns and returns null for a world Niagara never initialised", [this]()
		{
			AddExpectedError(TEXT("but Niagara has never encountered this world before"), EAutomationExpectedErrorFlags::Contains, 1);
			TestNull(TEXT("Get on an unknown world returns null"), FNiagaraWorldManager::Get(nullptr));
		});
	});

	Describe("World destruction", [this]()
	{
		It("removes the world manager once the world is destroyed and collected", [this]()
		{
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			const UWorld* WorldAddress = TestWorld.GetWorld();
			if (!TestTrue(TEXT("Fixture: the world has a manager before destruction"), HasManagerForWorld(WorldAddress)))
			{
				return;
			}

			TestWorld.Destroy(true);

			if (!TestFalse(TEXT("Fixture: the destroyed world is garbage collected"), TestWorld.GetWeakWorld().IsValid(true)))
			{
				return;
			}
			TestFalse(TEXT("No world manager remains for a destroyed world"), HasManagerForWorld(WorldAddress));
		});
	});

	Describe("World cleanup", [this]()
	{
		It("empties the component pool, runs queued deferred methods once and lets the world be collected", [this]()
		{
			FNiagaraScopedConsoleVariable PoolEnable(TEXT("FX.NiagaraComponentPool.Enable"), TEXT("1"));
			// Held strongly so the garbage collection below cannot take the system while the test still uses it.
			TStrongObjectPtr<UNiagaraSystem> System(CreateTransientEmptySystem(2));
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			UNiagaraComponentPool* Pool = TestWorld.GetComponentPool();
			if (!TestNotNull(TEXT("Fixture: the world has a component pool"), Pool))
			{
				return;
			}

			UNiagaraComponent* Free = Pool->CreateWorldParticleSystem(System.Get(), TestWorld.GetWorld(), ENCPoolMethod::ManualRelease);
			UNiagaraComponent* InUse = Pool->CreateWorldParticleSystem(System.Get(), TestWorld.GetWorld(), ENCPoolMethod::ManualRelease);
			if (Free == nullptr || InUse == nullptr)
			{
				AddError(TEXT("The pool did not create the cleanup components"));
				return;
			}
			Free->ReleaseToPool();
			TestTrue(TEXT("Fixture: the released component is free in the pool"), Free->PoolingMethod == ENCPoolMethod::FreeInPool);

			TSharedRef<int32> NumDeferredCalls = MakeShared<int32>(0);
			TestWorld.GetWorldManager()->GetDeferredMethodQueue().Enqueue(FNiagaraDeferredMethodQueue::FMethod::CreateLambda([NumDeferredCalls]() { ++(*NumDeferredCalls); }));

			TWeakObjectPtr<UNiagaraComponent> WeakFree = Free;
			TWeakObjectPtr<UNiagaraComponent> WeakInUse = InUse;
			TestWorld.Destroy(false);

			TestTrue(TEXT("World cleanup destroys the free pooled component"), !IsValid(Free) || Free->IsBeingDestroyed());
			TestTrue(TEXT("World cleanup takes the free component out of the pool"), Free->PoolingMethod == ENCPoolMethod::None);
			TestTrue(TEXT("World cleanup destroys the in-use pooled component"), !IsValid(InUse) || InUse->IsBeingDestroyed());
			TestEqual(TEXT("World cleanup runs a queued deferred method exactly once"), *NumDeferredCalls, 1);

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			TestFalse(TEXT("Nothing the pool held keeps the destroyed world alive"), TestWorld.GetWeakWorld().IsValid(true));
			TestFalse(TEXT("Pooled components of a destroyed world are collected"), WeakFree.IsValid(true) || WeakInUse.IsValid(true));
			TestEqual(TEXT("A queued deferred method does not run again after cleanup"), *NumDeferredCalls, 1);

			System->MarkAsGarbage();
			System.Reset();
		});

		It("tolerates parameter collection entries that garbage collection nulled", [this]()
		{
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
			if (!TestNotNull(TEXT("Fixture: the world has a manager"), WorldManager))
			{
				return;
			}

			UNiagaraParameterCollection* Collection = NewObject<UNiagaraParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient);
			UNiagaraParameterCollectionInstance* Instance = WorldManager->GetParameterCollection(Collection);
			if (!TestNotNull(TEXT("Fixture: the world manager creates a per-world collection instance"), Instance))
			{
				Collection->MarkAsGarbage();
				return;
			}
			TestTrue(TEXT("The per-world instance is outered to the world"), Instance->GetOuter() == TestWorld.GetWorld());
			TestTrue(TEXT("The same collection maps to the same per-world instance"), WorldManager->GetParameterCollection(Collection) == Instance);

			// Garbage collection nulls the manager's references to garbage objects, leaving null entries behind.
			TWeakObjectPtr<UNiagaraParameterCollectionInstance> WeakInstance = Instance;
			Collection->MarkAsGarbage();
			Instance->MarkAsGarbage();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			if (!TestFalse(TEXT("Fixture: the collection instance was collected"), WeakInstance.IsValid(true)))
			{
				return;
			}

			// World cleanup walks the collection entries and must skip the nulled ones.
			TestWorld.Destroy(true);
			TestFalse(TEXT("The world is collected after cleanup with nulled collection entries"), TestWorld.GetWeakWorld().IsValid(true));
		});
	});

	Describe("ObjectPool", [this]()
	{
		It("hands a returned object back to the next request for its class", [this]()
		{
			FNiagaraScopedConsoleVariable ObjectPoolEnable(TEXT("fx.Niagara.WorldManager.ObjectPoolEnabled"), TEXT("1"));
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game, false);
			FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
			if (!TestNotNull(TEXT("Fixture: the world has a manager"), WorldManager))
			{
				return;
			}

			bool bIsExisting = true;
			UObject* First = WorldManager->ObjectPoolGetOrCreate(USceneComponent::StaticClass(), bIsExisting);
			if (!TestNotNull(TEXT("The object pool creates an object"), First))
			{
				return;
			}
			TestFalse(TEXT("A first request reports a new object"), bIsExisting);
			TestTrue(TEXT("A new pooled object is of the requested class"), First->IsA<USceneComponent>());
			TestTrue(TEXT("A new pooled object is outered to the world"), First->GetOuter() == TestWorld.GetWorld());

			WorldManager->ObjectPoolReturn(First);

			UObject* Second = WorldManager->ObjectPoolGetOrCreate(USceneComponent::StaticClass(), bIsExisting);
			TestTrue(TEXT("The returned object is handed out again"), Second == First);
			TestTrue(TEXT("A reused object is reported as existing"), bIsExisting);

			UObject* Third = WorldManager->ObjectPoolGetOrCreate(USceneComponent::StaticClass(), bIsExisting);
			TestTrue(TEXT("An object still in use is never handed out twice"), Third != nullptr && Third != First);
			TestFalse(TEXT("An empty pool reports a new object"), bIsExisting);

			for (UObject* Object : { First, Third })
			{
				if (Object)
				{
					Object->MarkAsGarbage();
				}
			}
		});
	});

	Describe("EnqueueGlobalDeferredCallback", [this]()
	{
		It("runs a callback once, on the next world tick", [this]()
		{
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			if (!TestNotNull(TEXT("Fixture: the world has a manager"), TestWorld.GetWorldManager()))
			{
				return;
			}

			TestTrue(TEXT("The fixture begins play without an auth game mode"), TestWorld.GetWorld()->GetBegunPlay());
			const uint64 EngineFrame = UEngine::GetEngineFrameCounter();
			const double StartTime = TestWorld.GetWorld()->GetTimeSeconds();
			constexpr float Duration = 1.0f / 60.0f + 0.00001f;
			TestEqual(TEXT("Tick retains a small positive remainder"), TestWorld.Tick(Duration), 2);
			TestTrue(TEXT("Tick advances the full requested world time"), FMath::Abs((TestWorld.GetWorld()->GetTimeSeconds() - StartTime) - Duration) < 1.e-7);
			TestEqual(TEXT("World sub-ticks preserve the engine frame index"), UEngine::GetEngineFrameCounter(), EngineFrame);

			TSharedRef<int32> NumCalls = MakeShared<int32>(0);
			FNiagaraWorldManager::EnqueueGlobalDeferredCallback([NumCalls]() { ++(*NumCalls); });
			TestEqual(TEXT("A deferred callback does not run when enqueued"), *NumCalls, 0);

			TestWorld.Tick(1.0f / 60.0f);
			TestEqual(TEXT("A deferred callback runs on the next world tick"), *NumCalls, 1);

			TestWorld.Tick(2.0f / 60.0f);
			TestEqual(TEXT("A deferred callback runs only once"), *NumCalls, 1);
		});
	});
}

/**
 * World cleanup of a world that is simulating: destroying the world destroys the system simulations its manager owns, so
 * nothing outside the world (a held simulation reference, a pending render command) can keep executing against a dead
 * world. Activating a component needs a renderer, hence NonNullRHI and a class separate from the spec above.
 */
BEGIN_DEFINE_SPEC(FNiagaraWorldManagerSimulationSpec, "Niagara.Runtime.WorldManager.SimulationCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> Template;
END_DEFINE_SPEC(FNiagaraWorldManagerSimulationSpec)

void FNiagaraWorldManagerSimulationSpec::Define()
{
	using namespace UE::Niagara::RuntimeTest;

	BeforeEach([this]()
	{
		Template.Reset(LoadCompiledTemplateSystem(TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst")));
		TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template.IsValid());
	});

	AfterEach([this]()
	{
		Template.Reset();
	});

	It("destroys the system simulation of an active component when the world is destroyed", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector,
			FRotator::ZeroRotator, FVector(1.0), /*bAutoDestroy*/ false, /*bAutoActivate*/ false, ENCPoolMethod::None, /*bPreCullCheck*/ false);
		if (!TestNotNull(TEXT("Fixture: the component is created"), Component))
		{
			return;
		}
		FNiagaraScopedConsoleVariable RestoreSolo(TEXT("fx.Niagara.Rollback.RestoreSoloAfterReady"), TEXT("1"));
		// A test world has no views, so scalability would otherwise be free to cull the component.
		Component->SetAllowScalability(false);
		Component->Activate();
		const double ActivationDeadline = FPlatformTime::Seconds() + 30.0;
		while (EnumHasAnyFlags(Component->GetSoloReasons(), ENiagaraSoloReason::AwaitingActivation) && FPlatformTime::Seconds() < ActivationDeadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FlushRenderingCommands();
			FPlatformProcess::SleepNoStats(0.001f);
			Component->Activate();
		}
		TestWorld.Tick(2.0f / 30.0f, 1.0f / 30.0f);

		// Held like any external owner would hold it; the world manager must still shut it down.
		FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		if (Instance != nullptr)
		{
			Instance->WaitForConcurrentTickAndFinalize();
		}
		TSharedPtr<FNiagaraSystemSimulation, ESPMode::ThreadSafe> Simulation = Instance ? Instance->GetSystemSimulation() : nullptr;
		if (!TestTrue(TEXT("Fixture: the active component runs in a valid system simulation"), Component->IsActive() && Instance != nullptr && !Instance->IsSolo() && !Instance->IsComplete() && Simulation.IsValid() && Simulation->IsValid()))
		{
			return;
		}

		TestWorld.Destroy(false);

		TestFalse(TEXT("Destroying the world destroys its system simulations"), Simulation->IsValid());
		Instance = Controller->GetSystemInstance_Unsafe();
		TestTrue(TEXT("World destruction completes or releases the active system instance"), Instance == nullptr || Instance->IsComplete());
		Simulation.Reset();
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
