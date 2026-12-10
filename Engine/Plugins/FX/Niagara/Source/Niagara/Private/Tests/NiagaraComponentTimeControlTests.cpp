// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformTime.h"
#include "RenderingThread.h"
#include "NiagaraSoloReasonEnum.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraComponentTimeControlTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	const TCHAR* const DirectionalBurstPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst");

	constexpr float TickStep = 1.0f / 30.0f;
	constexpr float SeekDelta = 1.0f / 60.0f;

	/** Bound on every wait for a seek (10 simulated seconds). */
	constexpr int32 MaxSeekTicks = 300;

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

	UNiagaraComponent* SpawnInactive(UWorld* World, UNiagaraSystem* System)
	{
		UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, FVector::ZeroVector, FRotator::ZeroRotator,
			FVector(1.0), /*bAutoDestroy*/ false, /*bAutoActivate*/ false, ENCPoolMethod::None, /*bPreCullCheck*/ false);
		if (Component)
		{
			// A test world has no views, so scalability would otherwise be free to cull the component.
			Component->SetAllowScalability(false);
		}
		return Component;
	}

	float GetAge(UNiagaraComponent* Component)
	{
		FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		return Instance ? Instance->GetAge() : -1.0f;
	}

	int32 GetTickCount(UNiagaraComponent* Component)
	{
		const FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		return Instance ? Instance->GetTickCount() : INDEX_NONE;
	}

	int32 GetParticleCount(UNiagaraComponent* Component)
	{
		const FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		if (Instance == nullptr)
		{
			return INDEX_NONE;
		}
		int32 Count = 0;
		for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
		{
			Count += Emitter->GetNumParticles();
		}
		return Count;
	}

	float GetOldestParticleAge(UNiagaraComponent* Component)
	{
		const FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		const FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		if (Instance == nullptr)
		{
			return -1.0f;
		}
		float OldestAge = -1.0f;
		for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
		{
			const FNiagaraDataSetReaderFloat<float> Ages = FNiagaraDataSetAccessor<float>::CreateReader(Emitter->GetParticleData(), FName("Age"));
			if (!Ages.IsValid())
			{
				return -1.0f;
			}
			for (int32 Particle = 0; Particle < Emitter->GetNumParticles(); ++Particle)
			{
				OldestAge = FMath::Max(OldestAge, Ages.GetSafe(Particle, -1.0f));
			}
		}
		return OldestAge;
	}

	/**
	 * A component in DesiredAge mode. Desired age is applied by the component's own tick function, which only runs for solo
	 * instances (batched ones are ticked by the world manager), so the component is solo, as sequencer-driven components are.
	 * Explicit registration also supports worlds whose actors have not yet begun play.
	 */
	UNiagaraComponent* SpawnDesiredAgeComponent(UWorld* World, UNiagaraSystem* System)
	{
		UNiagaraComponent* Component = SpawnInactive(World, System);
		if (Component)
		{
			Component->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
			Component->SetSeekDelta(SeekDelta);
			Component->SetForceSolo(true);
			Component->RegisterAllComponentTickFunctions(true);
			if (!ActivateReady(Component))
			{
				return nullptr;
			}
		}
		return Component;
	}

	template<typename PredicateType>
	bool TickUntil(FNiagaraRuntimeTestWorld& TestWorld, PredicateType&& Predicate)
	{
		for (int32 NumTicks = 0; NumTicks <= MaxSeekTicks; ++NumTicks)
		{
			if (Predicate())
			{
				return true;
			}
			TestWorld.Tick(TickStep, TickStep);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return false;
	}
}

/**
 * Time control of a running Niagara component in a simulating game world: desired age with seeking, seeking back to the
 * start, and custom time dilation. Catches sequencer and cinematic timing errors: a seek that never reaches its target,
 * a seek back that does not restart the effect, and a dilation that is ignored. Simulation needs a renderer, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraComponentTimeControlSpec, "Niagara.Runtime.Component.TimeControl",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> Template;
END_DEFINE_SPEC(FNiagaraComponentTimeControlSpec)

void FNiagaraComponentTimeControlSpec::Define()
{
	using namespace NiagaraComponentTimeControlTestsLocal;

	BeforeEach([this]()
	{
		Template.Reset(LoadCompiledTemplateSystem(DirectionalBurstPath));
		TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template.IsValid());
	});

	AfterEach([this]()
	{
		Template.Reset();
	});

	It("DesiredAge mode moves the instance to the desired age in SeekDelta steps", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = SpawnDesiredAgeComponent(TestWorld.GetWorld(), Template.Get());
		if (!TestTrue(TEXT("Fixture: the DesiredAge component is active"), Component != nullptr && TickUntil(TestWorld, [Component]() { return Component->IsActive() && !EnumHasAnyFlags(Component->GetSoloReasons(), ENiagaraSoloReason::AwaitingActivation) && GetAge(Component) >= 0.0f; })))
		{
			return;
		}

		const int32 TickCountBeforeSeek = GetTickCount(Component);
		Component->SetDesiredAge(1.0f);
		const bool bReached = TickUntil(TestWorld, [Component]() { return GetAge(Component) >= 1.0f - SeekDelta - UE_KINDA_SMALL_NUMBER; });
		TestTrue(*FString::Printf(TEXT("The instance reaches the desired age 1.0 within %d world ticks"), MaxSeekTicks), bReached);
		const float Age = GetAge(Component);
		TestTrue(TEXT("The age lands within one SeekDelta of the desired age and never passes it"), Age >= 1.0f - SeekDelta - UE_KINDA_SMALL_NUMBER && Age <= 1.0f + UE_KINDA_SMALL_NUMBER);
		const float Steps = Age / SeekDelta;
		TestTrue(TEXT("The age advances in whole SeekDelta steps"), TickCountBeforeSeek != INDEX_NONE && FMath::IsNearlyEqual(Steps, float(GetTickCount(Component) - TickCountBeforeSeek), 1.0e-2f));

		// The readiness tolerance permits one remaining seek step.
		TestWorld.Tick(TickStep, TickStep);
		const float SettledAge = GetAge(Component);
		TestTrue(TEXT("Completing the seek stays within the desired age"), SettledAge >= 1.0f - SeekDelta - UE_KINDA_SMALL_NUMBER && SettledAge <= 1.0f + UE_KINDA_SMALL_NUMBER);
		TestWorld.Tick(5.0f * TickStep, TickStep);
		TestTrue(TEXT("The age holds at the desired age while the desired age does not change"), FMath::IsNearlyEqual(GetAge(Component), SettledAge));

		TestWorld.Destroy(false);
	});

	It("DesiredAge mode restarts the instance at age 0 when the desired age moves back to 0", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = SpawnDesiredAgeComponent(TestWorld.GetWorld(), Template.Get());
		if (!TestTrue(TEXT("Fixture: the DesiredAge component is active"), Component != nullptr && TickUntil(TestWorld, [Component]() { return Component->IsActive() && !EnumHasAnyFlags(Component->GetSoloReasons(), ENiagaraSoloReason::AwaitingActivation) && GetAge(Component) >= 0.0f; })))
		{
			return;
		}
		Component->SetDesiredAge(0.5f);
		if (!TestTrue(TEXT("Fixture: the instance seeks forward to the desired age 0.5"), TickUntil(TestWorld, [Component]() { return GetAge(Component) >= 0.5f - SeekDelta - UE_KINDA_SMALL_NUMBER; })))
		{
			return;
		}

		if (!TestTrue(TEXT("Fixture: the forward seek has live particles to clear"), GetParticleCount(Component) > 0 && GetOldestParticleAge(Component) > 0.0f))
		{
			return;
		}
		Component->SetDesiredAge(0.0f);
		TestWorld.Tick(TickStep, TickStep);
		TestTrue(TEXT("Moving the desired age back to 0 resets the instance to age 0"), FMath::IsNearlyZero(GetAge(Component), UE_KINDA_SMALL_NUMBER));
		// ResetAll defers replacing particle buffers until simulation resumes.
		Component->SetDesiredAge(2.0f * SeekDelta);
		if (TestTrue(TEXT("The reset instance resumes simulation"), TickUntil(TestWorld, [Component]() { return GetAge(Component) >= 2.0f * SeekDelta - UE_KINDA_SMALL_NUMBER; })))
		{
			const float OldestAge = GetOldestParticleAge(Component);
			TestTrue(*FString::Printf(TEXT("Resuming after a backward seek replaces aged particles (count %d, oldest age %g)"), GetParticleCount(Component), OldestAge), GetParticleCount(Component) > 0 && OldestAge >= 0.0f && OldestAge <= 2.0f * SeekDelta + UE_KINDA_SMALL_NUMBER);
		}

		TestWorld.Destroy(false);
	});

	It("SetCustomTimeDilation scales how far a world tick advances the instance", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Dilated = SpawnInactive(TestWorld.GetWorld(), Template.Get());
		if (!TestNotNull(TEXT("Fixture: the component is created"), Dilated))
		{
			return;
		}
		if (!TestTrue(TEXT("Fixture: the dilated component finishes activation"), ActivateReady(Dilated)))
		{
			return;
		}
		if (!TestTrue(TEXT("Fixture: the component is active and has aged"), TickUntil(TestWorld, [Dilated]() { return Dilated->IsActive() && GetAge(Dilated) > 0.0f; })))
		{
			return;
		}

		Dilated->SetCustomTimeDilation(0.5f);
		const float AgeBefore = GetAge(Dilated);
		const int32 NumTicks = 6;
		TestWorld.Tick(float(NumTicks) * TickStep, TickStep);

		// Expected value from the contract: the instance advances by dilation x world time.
		TestEqual(TEXT("A dilation of 0.5 advances the instance by half the world time"), GetAge(Dilated) - AgeBefore, 0.5f * float(NumTicks) * TickStep, 1.0e-4f);

		TestWorld.Destroy(false);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
