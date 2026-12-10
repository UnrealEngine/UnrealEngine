// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "NiagaraSoloReasonEnum.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformTime.h"
#include "RenderingThread.h"
#include "NiagaraCommon.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"

namespace NiagaraSystemUpdateContextTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	const TCHAR* const TargetSystemPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst");
	const TCHAR* const OtherSystemPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst");

	constexpr float TickStep = 1.0f / 30.0f;

	bool ActivateReady(UNiagaraComponent* Component)
	{
		// Wait for PSOs without aging one-shot systems while other fixtures are still activating.
		Component->Activate(true);
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		while (EnumHasAnyFlags(Component->GetSoloReasons(), ENiagaraSoloReason::AwaitingActivation) && FPlatformTime::Seconds() < Deadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FlushRenderingCommands();
			FPlatformProcess::SleepNoStats(0.001f);
			Component->Activate(true);
		}
		return Component->IsActive() && !EnumHasAnyFlags(Component->GetSoloReasons(), ENiagaraSoloReason::AwaitingActivation);
	}

	/** A registered, active component that is never culled by scalability (a test world has no views). */
	UNiagaraComponent* SpawnActive(UWorld* World, UNiagaraSystem* System)
	{
		UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, FVector::ZeroVector, FRotator::ZeroRotator,
			FVector(1.0), /*bAutoDestroy*/ false, /*bAutoActivate*/ false, ENCPoolMethod::None, /*bPreCullCheck*/ false);
		if (Component)
		{
			Component->SetAllowScalability(false);
			if (!ActivateReady(Component))
			{
				return nullptr;
			}
		}
		return Component;
	}

	FNiagaraSystemInstance* GetInstance(UNiagaraComponent* Component)
	{
		FNiagaraSystemInstanceControllerPtr Controller = Component ? Component->GetSystemInstanceController() : nullptr;
		return Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
	}

	/** Identity and age of a component's instance at one point in time. */
	struct FInstanceSnapshot
	{
		bool bValid = false;
		FNiagaraSystemInstanceID Id = 0;
		float Age = 0.0f;

		static FInstanceSnapshot Take(UNiagaraComponent* Component)
		{
			FInstanceSnapshot Snapshot;
			if (FNiagaraSystemInstance* Instance = GetInstance(Component))
			{
				Snapshot.bValid = true;
				Snapshot.Id = Instance->GetId();
				Snapshot.Age = Instance->GetAge();
			}
			return Snapshot;
		}
	};

	/** Two components on the target system and one on another system, all running and aged. */
	struct FUpdateContextScene
	{
		UNiagaraComponent* TargetA = nullptr;
		UNiagaraComponent* TargetB = nullptr;
		UNiagaraComponent* Other = nullptr;

		bool Create(FAutomationTestBase& Test, FNiagaraRuntimeTestWorld& TestWorld, UNiagaraSystem* TargetSystem, UNiagaraSystem* OtherSystem)
		{
			TargetA = SpawnActive(TestWorld.GetWorld(), TargetSystem);
			TargetB = SpawnActive(TestWorld.GetWorld(), TargetSystem);
			Other = SpawnActive(TestWorld.GetWorld(), OtherSystem);
			for (int32 Tick = 0; Tick < 300; ++Tick)
			{
				const FInstanceSnapshot A = FInstanceSnapshot::Take(TargetA);
				const FInstanceSnapshot B = FInstanceSnapshot::Take(TargetB);
				const FInstanceSnapshot C = FInstanceSnapshot::Take(Other);
				if (A.bValid && B.bValid && C.bValid && A.Age > 0.0f && B.Age > 0.0f && C.Age > 0.0f)
				{
					break;
				}
				TestWorld.Tick(TickStep, TickStep);
				FPlatformProcess::SleepNoStats(0.001f);
			}
			for (UNiagaraComponent* Component : { TargetA, TargetB, Other })
			{
				const FInstanceSnapshot Snapshot = FInstanceSnapshot::Take(Component);
				if (!Test.TestTrue(TEXT("Fixture: every component runs an instance that has aged"), Component != nullptr && Component->IsActive() && Snapshot.bValid && Snapshot.Age > 0.0f))
				{
					return false;
				}
			}
			return true;
		}
	};
}

/**
 * FNiagaraSystemUpdateContext on live instances in a simulating game world: Add(System, bReInit) followed by CommitUpdate
 * rebuilds (bReInit) or restarts (reset only) the running instances of that system, and only of that system. Catches stale
 * instances surviving a reinitialisation (they keep running against data the edit or compile replaced), a reset that does
 * not restart, and a context that disturbs instances of unrelated systems. RequestCompile(bForce, UpdateContext) hands
 * the compiled system to the caller's context instead of committing its own, so the caller's commit must rebuild the
 * live instances; catches a compile path that leaves them running on the replaced data until something else resets them.
 * Simulation needs a renderer, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraSystemUpdateContextSpec, "Niagara.Runtime.SystemUpdateContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> TargetSystem;
	TStrongObjectPtr<UNiagaraSystem> OtherSystem;
END_DEFINE_SPEC(FNiagaraSystemUpdateContextSpec)

void FNiagaraSystemUpdateContextSpec::Define()
{
	using namespace NiagaraSystemUpdateContextTestsLocal;

	BeforeEach([this]()
	{
		UNiagaraSystem* TargetTemplate = LoadCompiledTemplateSystem(TargetSystemPath);
		UNiagaraSystem* OtherTemplate = LoadCompiledTemplateSystem(OtherSystemPath);
		TargetSystem.Reset(TargetTemplate ? DuplicateObject<UNiagaraSystem>(TargetTemplate, GetTransientPackage()) : nullptr);
		OtherSystem.Reset(OtherTemplate ? DuplicateObject<UNiagaraSystem>(OtherTemplate, GetTransientPackage()) : nullptr);
		for (UNiagaraSystem* System : { TargetSystem.Get(), OtherSystem.Get() })
		{
			if (System)
			{
				System->RequestCompile(false);
				System->WaitForCompilationComplete(false, false);
				TestFalse(TEXT("Duplicated fixture compilation finishes"), System->HasOutstandingCompilationRequests());
			}
		}
		TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), TargetSystem.IsValid());
		TestTrue(TEXT("Fixture: the RadialBurst template loads, compiles and is ready to run"), OtherSystem.IsValid());
	});

	AfterEach([this]()
	{
		TargetSystem.Reset();
		OtherSystem.Reset();
	});

	It("with bReInit replaces the instances of the added system and leaves other systems' instances untouched", [this]()
	{
		if (!TargetSystem.IsValid() || !OtherSystem.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		FUpdateContextScene Scene;
		if (!Scene.Create(*this, TestWorld, TargetSystem.Get(), OtherSystem.Get()))
		{
			return;
		}
		const FInstanceSnapshot BeforeA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot BeforeB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot BeforeOther = FInstanceSnapshot::Take(Scene.Other);

		FNiagaraSystemUpdateContext UpdateContext;
		UpdateContext.Add(TargetSystem.Get(), /*bReInit*/ true);
		UpdateContext.CommitUpdate();

		const FInstanceSnapshot AfterA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot AfterB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot AfterOther = FInstanceSnapshot::Take(Scene.Other);
		TestTrue(TEXT("A reinitialised component stays active"), Scene.TargetA->IsActive() && Scene.TargetB->IsActive());
		TestTrue(TEXT("Reinit gives the first component of the added system a new instance"), AfterA.bValid && AfterA.Id != BeforeA.Id);
		TestTrue(TEXT("Reinit gives the second component of the added system a new instance"), AfterB.bValid && AfterB.Id != BeforeB.Id);
		TestTrue(TEXT("Reinit keeps a component on another system active"), Scene.Other->IsActive());
		TestTrue(TEXT("Reinit keeps the instance of a component on another system"), AfterOther.bValid && AfterOther.Id == BeforeOther.Id);
		TestEqual(TEXT("Reinit does not restart the instance of a component on another system"), AfterOther.Age, BeforeOther.Age);

		TestWorld.Destroy(false);
	});

	It("without bReInit restarts the instances of the added system at age 0 in place and leaves other systems' instances untouched", [this]()
	{
		if (!TargetSystem.IsValid() || !OtherSystem.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		FUpdateContextScene Scene;
		if (!Scene.Create(*this, TestWorld, TargetSystem.Get(), OtherSystem.Get()))
		{
			return;
		}
		const FInstanceSnapshot BeforeA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot BeforeB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot BeforeOther = FInstanceSnapshot::Take(Scene.Other);

		FNiagaraSystemUpdateContext UpdateContext;
		UpdateContext.Add(TargetSystem.Get(), /*bReInit*/ false);
		UpdateContext.CommitUpdate();

		const FInstanceSnapshot AfterA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot AfterB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot AfterOther = FInstanceSnapshot::Take(Scene.Other);
		TestTrue(TEXT("A reset component stays active"), Scene.TargetA->IsActive() && Scene.TargetB->IsActive());
		TestTrue(TEXT("Reset keeps the instances of the added system"), AfterA.bValid && AfterA.Id == BeforeA.Id && AfterB.bValid && AfterB.Id == BeforeB.Id);
		TestTrue(TEXT("Reset restarts the instances of the added system at age 0"), FMath::IsNearlyZero(AfterA.Age) && FMath::IsNearlyZero(AfterB.Age));
		TestTrue(TEXT("Reset keeps a component on another system active"), Scene.Other->IsActive());
		TestTrue(TEXT("Reset keeps the instance of a component on another system"), AfterOther.bValid && AfterOther.Id == BeforeOther.Id);
		TestEqual(TEXT("Reset does not restart the instance of a component on another system"), AfterOther.Age, BeforeOther.Age);

		TestWorld.Destroy(false);
	});

#if WITH_EDITORONLY_DATA
	It("receives the system from RequestCompile and on commit gives the system's live instances new instances built against the compiled data", [this]()
	{
		if (!TargetSystem.IsValid() || !OtherSystem.IsValid())
		{
			return;
		}
		// A duplicate, so the forced compile and the reinit touch no shared plugin asset.
		TStrongObjectPtr<UNiagaraSystem> CompiledSystem(DuplicateObject<UNiagaraSystem>(TargetSystem.Get(), GetTransientPackage()));
		if (!TestTrue(TEXT("Fixture: the template duplicates"), CompiledSystem.IsValid()))
		{
			return;
		}
		CompiledSystem->SetFlags(RF_Transient);
		ON_SCOPE_EXIT
		{
			CompiledSystem->MarkAsGarbage();
		};
		CompiledSystem->RequestCompile(/*bForce*/ false);
		CompiledSystem->WaitForCompilationComplete(true, false);
		if (!TestTrue(TEXT("Fixture: the duplicate compiles and is ready to run"), CompiledSystem->IsReadyToRun()))
		{
			return;
		}

		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		FUpdateContextScene Scene;
		if (!Scene.Create(*this, TestWorld, CompiledSystem.Get(), OtherSystem.Get()))
		{
			return;
		}
		const FInstanceSnapshot BeforeA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot BeforeB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot BeforeOther = FInstanceSnapshot::Take(Scene.Other);
		const uint32 RevisionBefore = CompiledSystem->GetInstanceRevision();

		FNiagaraSystemUpdateContext UpdateContext;
		TestTrue(TEXT("The forced request launches compilation"), CompiledSystem->RequestCompile(/*bForce*/ true, &UpdateContext));
		const FInstanceSnapshot PendingA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot PendingB = FInstanceSnapshot::Take(Scene.TargetB);
		TestTrue(TEXT("RequestCompile preserves the first live instance until the caller commits"), PendingA.bValid && PendingA.Id == BeforeA.Id);
		TestTrue(TEXT("RequestCompile preserves the second live instance until the caller commits"), PendingB.bValid && PendingB.Id == BeforeB.Id);
		TestEqual(TEXT("RequestCompile preserves the revision until the caller commits"), CompiledSystem->GetInstanceRevision(), RevisionBefore);
		TestTrue(TEXT("RequestCompile adds the compiled system to the given context for a reinit"), UpdateContext.IsSystemAdded(CompiledSystem.Get(), /*bReInit*/ true));
		UpdateContext.CommitUpdate();

		const FInstanceSnapshot AfterA = FInstanceSnapshot::Take(Scene.TargetA);
		const FInstanceSnapshot AfterB = FInstanceSnapshot::Take(Scene.TargetB);
		const FInstanceSnapshot AfterOther = FInstanceSnapshot::Take(Scene.Other);
		TestTrue(TEXT("The commit gives the first component of the compiled system a new instance"), AfterA.bValid && AfterA.Id != BeforeA.Id);
		TestTrue(TEXT("The commit gives the second component of the compiled system a new instance"), AfterB.bValid && AfterB.Id != BeforeB.Id);
		TestTrue(TEXT("The commit and compilation advance the system's instance revision"), CompiledSystem->GetInstanceRevision() != RevisionBefore);
		TestTrue(TEXT("The commit keeps the instance of a component on another system"), AfterOther.bValid && AfterOther.Id == BeforeOther.Id);
		TestEqual(TEXT("The commit does not restart the instance of a component on another system"), AfterOther.Age, BeforeOther.Age);

		CompiledSystem->WaitForCompilationComplete(true, false);
		TestWorld.Tick(3.0f * TickStep, TickStep);
		FNiagaraSystemInstance* Rebuilt = GetInstance(Scene.TargetA);
		TestTrue(TEXT("Once the compile lands the compiled system is ready to run"), CompiledSystem->IsReadyToRun());
		TestTrue(TEXT("After the compile lands the component runs an instance built against the current compiled data"),
			Scene.TargetA->IsActive() && Rebuilt != nullptr && !Rebuilt->IsBuiltAgainstStaleSystem() && Rebuilt->GetAge() > 0.0f);

		TestWorld.Destroy(false);
	});
#endif
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
