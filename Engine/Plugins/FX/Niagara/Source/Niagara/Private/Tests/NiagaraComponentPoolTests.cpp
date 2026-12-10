// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "NiagaraComponent.h"
#include "NiagaraComponentPool.h"
#include "NiagaraSystem.h"
#include "NiagaraWorldManager.h"
#include "NiagaraRuntimeTestWorld.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraComponentPoolTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	/** Pool bound used by every case: small enough that a third release must overflow it. */
	constexpr uint32 TestMaxPoolSize = 2;

	/** Counts the components of System that the pool holds as free in World (pooled components are outered to the world settings). */
	int32 CountFreeInPool(UWorld* World, UNiagaraSystem* System)
	{
		int32 Count = 0;
		if (AWorldSettings* WorldSettings = World ? World->GetWorldSettings(false, false) : nullptr)
		{
			TArray<UNiagaraComponent*> Components;
			WorldSettings->GetComponents(Components);
			for (UNiagaraComponent* Component : Components)
			{
				if (IsValid(Component) && Component->GetAsset() == System && Component->PoolingMethod == ENCPoolMethod::FreeInPool)
				{
					++Count;
				}
			}
		}
		return Count;
	}

	/** True when the component was destroyed (or is being destroyed) rather than kept for reuse. */
	bool WasDestroyed(const UNiagaraComponent* Component)
	{
		return !IsValid(Component) || Component->IsBeingDestroyed();
	}
}

/**
 * Component pool contract for callers that create pooled components and release them while inactive. Nothing is
 * activated, so the spec needs no renderer. Catches: no reuse, unbounded pool growth, state leaking between pool users
 * (transform, scale, attachment, shadow, cull distance), pooling while the pool is disabled, entries that survive
 * ClearPool / RemoveComponentsBySystem / Cleanup, and crashes when cleaning up a pool that holds mixed state.
 */
BEGIN_DEFINE_SPEC(FNiagaraComponentPoolSpec, "Niagara.Runtime.ComponentPool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld> TestWorld;
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable> PoolEnableCVar;
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> SystemA;
	TStrongObjectPtr<UNiagaraSystem> SystemB;

	UNiagaraComponent* Create(UNiagaraSystem* System) const
	{
		return TestWorld->GetComponentPool()->CreateWorldParticleSystem(System, TestWorld->GetWorld(), ENCPoolMethod::ManualRelease);
	}
END_DEFINE_SPEC(FNiagaraComponentPoolSpec)

void FNiagaraComponentPoolSpec::Define()
{
	using namespace NiagaraComponentPoolTestsLocal;

	BeforeEach([this]()
	{
		PoolEnableCVar = MakeUnique<FNiagaraScopedConsoleVariable>(TEXT("FX.NiagaraComponentPool.Enable"), TEXT("1"));
		TestWorld = MakeUnique<FNiagaraRuntimeTestWorld>(EWorldType::Game);
		SystemA.Reset(CreateTransientEmptySystem(TestMaxPoolSize));
		SystemB.Reset(CreateTransientEmptySystem(TestMaxPoolSize));
		TestTrue(TEXT("Fixture: the transient game world has a Niagara component pool"), TestWorld->GetComponentPool() != nullptr);
	});

	AfterEach([this]()
	{
		TestWorld.Reset();
		PoolEnableCVar.Reset();
		for (TStrongObjectPtr<UNiagaraSystem>* System : { &SystemA, &SystemB })
		{
			if (System->IsValid())
			{
				(*System)->MarkAsGarbage();
			}
			System->Reset();
		}
	});

	Describe("CreateWorldParticleSystem", [this]()
	{
		It("hands a released component back to the next caller of the same template, and not to another template", [this]()
		{
			UNiagaraComponent* First = Create(SystemA.Get());
			if (!TestNotNull(TEXT("A pooled component is created"), First))
			{
				return;
			}
			TestTrue(TEXT("A new pooled component carries the caller's pooling method"), First->PoolingMethod == ENCPoolMethod::ManualRelease);

			First->ReleaseToPool();
			TestTrue(TEXT("An inactive ManualRelease component is reclaimed at once"), First->PoolingMethod == ENCPoolMethod::FreeInPool);
			TestFalse(TEXT("A reclaimed component is kept, not destroyed"), WasDestroyed(First));
			TestEqual(TEXT("The pool holds the reclaimed component"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), 1);

			UNiagaraComponent* OtherTemplate = Create(SystemB.Get());
			TestTrue(TEXT("A different template never receives the reclaimed component"), OtherTemplate != nullptr && OtherTemplate != First);

			UNiagaraComponent* Second = Create(SystemA.Get());
			TestTrue(TEXT("The same template receives the reclaimed component"), Second == First);
			TestTrue(TEXT("A reused component carries the new caller's pooling method"), First->PoolingMethod == ENCPoolMethod::ManualRelease);
			TestEqual(TEXT("A reused component is no longer free in the pool"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), 0);
		});

		It("resets transform, attachment, shadow and cull distance on reclaim so the next user starts clean", [this]()
		{
			UNiagaraComponent* Component = Create(SystemA.Get());
			USceneComponent* Parent = NewObject<USceneComponent>(TestWorld->GetWorld()->GetWorldSettings(), TEXT("NiagaraPoolTestParent"));
			if (!TestNotNull(TEXT("A pooled component is created"), Component) || !TestNotNull(TEXT("Fixture: parent component"), Parent))
			{
				return;
			}

			// Leave every piece of state a previous user could leak.
			Component->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform);
			Component->SetRelativeScale3D(FVector(3.0f, 4.0f, 5.0f));
			Component->SetAbsolute(true, true, true);
			Component->SetCastShadow(true);
			Component->SetCullDistance(500.0f);
			Component->SetVisibility(true);

			Component->ReleaseToPool();
			TestTrue(TEXT("Reclaimed component is free in the pool"), Component->PoolingMethod == ENCPoolMethod::FreeInPool);
			TestNull(TEXT("Reclaim detaches the component from its parent"), Component->GetAttachParent());
			TestTrue(TEXT("Reclaim resets relative scale to 1"), Component->GetRelativeScale3D().Equals(FVector::OneVector));
			TestFalse(TEXT("Reclaim clears absolute location"), Component->IsUsingAbsoluteLocation());
			TestFalse(TEXT("Reclaim clears absolute rotation"), Component->IsUsingAbsoluteRotation());
			TestFalse(TEXT("Reclaim clears absolute scale"), Component->IsUsingAbsoluteScale());
			TestFalse(TEXT("Reclaim clears CastShadow"), Component->CastShadow != 0);
			TestEqual(TEXT("Reclaim resets the cull distance to FLT_MAX"), Component->LDMaxDrawDistance, FLT_MAX);

			UNiagaraComponent* Reused = Create(SystemA.Get());
			TestTrue(TEXT("The reset component is the one handed out next"), Reused == Component);
			TestTrue(TEXT("A reused component is visible again"), Component->GetVisibleFlag());

			Parent->MarkAsGarbage();
		});

		It("creates a component that is not pooled when pooling is disabled", [this]()
		{
			PoolEnableCVar->Set(TEXT("0"));

			UNiagaraComponent* First = Create(SystemA.Get());
			if (!TestNotNull(TEXT("A component is still created with pooling disabled"), First))
			{
				return;
			}
			First->ReleaseToPool();
			TestTrue(TEXT("Releasing with pooling disabled destroys the component instead of pooling it"), WasDestroyed(First));
			TestEqual(TEXT("Nothing is pooled with pooling disabled"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), 0);

			UNiagaraComponent* Second = Create(SystemA.Get());
			TestTrue(TEXT("The next caller gets a fresh component"), Second != nullptr && Second != First);

			if (Second)
			{
				Second->ReleaseToPool();
			}
		});
	});

	Describe("MaxPoolSize", [this]()
	{
		It("never holds more free components than the template's MaxPoolSize and destroys the overflow", [this]()
		{
			TArray<UNiagaraComponent*> Released;
			for (int32 Index = 0; Index < int32(TestMaxPoolSize) + 1; ++Index)
			{
				UNiagaraComponent* Component = Create(SystemA.Get());
				if (Component == nullptr)
				{
					AddError(TEXT("A component was not created for the pool overflow test"));
					return;
				}
				Released.Add(Component);
			}
			if (!TestEqual(TEXT("Three distinct components are created"), TSet<UNiagaraComponent*>(Released).Num(), int32(TestMaxPoolSize) + 1))
			{
				return;
			}

			for (UNiagaraComponent* Component : Released)
			{
				Component->ReleaseToPool();
			}

			TestEqual(TEXT("The pool holds exactly MaxPoolSize free components"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), int32(TestMaxPoolSize));
			int32 NumDestroyed = 0;
			for (UNiagaraComponent* Component : Released)
			{
				NumDestroyed += WasDestroyed(Component) ? 1 : 0;
			}
			TestEqual(TEXT("The release that overflows MaxPoolSize destroys its component"), NumDestroyed, 1);

			int32 NumReused = 0;
			for (int32 Index = 0; Index < int32(TestMaxPoolSize) + 1; ++Index)
			{
				NumReused += Released.Contains(Create(SystemA.Get())) ? 1 : 0;
			}
			TestEqual(TEXT("Only MaxPoolSize components are handed out again"), NumReused, int32(TestMaxPoolSize));
		});
	});

	Describe("ClearPool", [this]()
	{
		It("destroys the free components of one template and keeps the others", [this]()
		{
			UNiagaraComponent* ComponentA = Create(SystemA.Get());
			UNiagaraComponent* ComponentB = Create(SystemB.Get());
			if (ComponentA == nullptr || ComponentB == nullptr)
			{
				AddError(TEXT("The template components were not created"));
				return;
			}
			ComponentA->ReleaseToPool();
			ComponentB->ReleaseToPool();

			TestWorld->GetComponentPool()->ClearPool(SystemA.Get());

			TestTrue(TEXT("ClearPool destroys the cleared template's free component"), WasDestroyed(ComponentA));
			TestEqual(TEXT("ClearPool leaves no free component of the cleared template"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), 0);
			TestFalse(TEXT("ClearPool keeps other templates' free components"), WasDestroyed(ComponentB));
			UNiagaraComponent* Replacement = Create(SystemA.Get());
			TestTrue(TEXT("A cleared template gets a new component"), Replacement != nullptr && Replacement != ComponentA);
			TestTrue(TEXT("Other templates still reuse their free component"), Create(SystemB.Get()) == ComponentB);
		});
	});

	Describe("RemoveComponentsBySystem", [this]()
	{
		It("destroys the free components of one template and keeps the others", [this]()
		{
			UNiagaraComponent* ComponentA = Create(SystemA.Get());
			UNiagaraComponent* ComponentB = Create(SystemB.Get());
			if (ComponentA == nullptr || ComponentB == nullptr)
			{
				AddError(TEXT("The template components were not created"));
				return;
			}
			ComponentA->ReleaseToPool();
			ComponentB->ReleaseToPool();

			TestWorld->GetComponentPool()->RemoveComponentsBySystem(SystemA.Get());

			TestTrue(TEXT("RemoveComponentsBySystem destroys the template's free component"), WasDestroyed(ComponentA));
			TestEqual(TEXT("RemoveComponentsBySystem leaves no free component of the template"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()), 0);
			TestFalse(TEXT("RemoveComponentsBySystem keeps other templates' free components"), WasDestroyed(ComponentB));
			UNiagaraComponent* Replacement = Create(SystemA.Get());
			TestTrue(TEXT("A removed template gets a new component"), Replacement != nullptr && Replacement != ComponentA);
			TestTrue(TEXT("Other templates still reuse their free component"), Create(SystemB.Get()) == ComponentB);
		});
	});

	Describe("Cleanup", [this]()
	{
		It("destroys free and in-use pooled components of the world and tolerates being called again", [this]()
		{
			UNiagaraComponent* FreeA = Create(SystemA.Get());
			UNiagaraComponent* FreeB = Create(SystemB.Get());
			UNiagaraComponent* InUse = Create(SystemA.Get());
			UNiagaraComponent* AttachedChild = Create(SystemB.Get());
			if (!TestTrue(TEXT("Pooled components are created"), FreeA && FreeB && InUse && AttachedChild))
			{
				return;
			}
			FreeA->ReleaseToPool();
			FreeB->ReleaseToPool();
			// An in-use component attached to a free one: destroying the parent detaches the child during cleanup.
			AttachedChild->AttachToComponent(FreeA, FAttachmentTransformRules::KeepRelativeTransform);

			UNiagaraComponentPool* Pool = TestWorld->GetComponentPool();
			Pool->Cleanup(TestWorld->GetWorld());

			TestTrue(TEXT("Cleanup destroys free components"), WasDestroyed(FreeA) && WasDestroyed(FreeB));
			TestTrue(TEXT("Cleanup destroys in-use ManualRelease components outered to the world"), WasDestroyed(InUse) && WasDestroyed(AttachedChild));
			TestEqual(TEXT("Cleanup leaves no free component"), CountFreeInPool(TestWorld->GetWorld(), SystemA.Get()) + CountFreeInPool(TestWorld->GetWorld(), SystemB.Get()), 0);

			Pool->Cleanup(TestWorld->GetWorld());
			Pool->Cleanup(nullptr);

			UNiagaraComponent* AfterCleanup = Create(SystemA.Get());
			TestTrue(TEXT("The pool keeps working after cleanup and hands out a new component"), AfterCleanup != nullptr && AfterCleanup != FreeA && AfterCleanup != InUse);
		});
	});

	Describe("World teardown", [this]()
	{
		It("destroys every pooled component of the world during world cleanup", [this]()
		{
			UNiagaraComponent* Free = Create(SystemA.Get());
			UNiagaraComponent* InUse = Create(SystemB.Get());
			if (Free == nullptr || InUse == nullptr)
			{
				AddError(TEXT("Pooled components were not created"));
				return;
			}
			Free->ReleaseToPool();

			TestWorld->Destroy(false);

			TestTrue(TEXT("World cleanup destroys free pooled components"), WasDestroyed(Free));
			TestTrue(TEXT("World cleanup takes free components out of the pool"), Free->PoolingMethod == ENCPoolMethod::None);
			TestTrue(TEXT("World cleanup destroys in-use pooled components"), WasDestroyed(InUse));
			TestTrue(TEXT("World cleanup takes in-use components out of pooling"), InUse->PoolingMethod == ENCPoolMethod::None);
		});

		// Cooked builds treat a component that is still registered after world cleanup as fatal.
		It("leaves no registered component of a template with MaxPoolSize 0 after world cleanup", [this]()
		{
			TStrongObjectPtr<UNiagaraSystem> UnpooledSystem(CreateTransientEmptySystem(0));
			UNiagaraComponent* Component = TestWorld->GetComponentPool()->CreateWorldParticleSystem(UnpooledSystem.Get(), TestWorld->GetWorld(), ENCPoolMethod::AutoRelease);
			if (!TestNotNull(TEXT("A component is created for a template with MaxPoolSize 0"), Component))
			{
				return;
			}
			Component->RegisterComponentWithWorld(TestWorld->GetWorld());
			TestTrue(TEXT("Fixture: the component is registered with the world"), Component->IsRegistered());

			TestWorld->Destroy(false);

			TestFalse(TEXT("World cleanup unregisters the component"), Component->IsRegistered());
			TestTrue(TEXT("World cleanup destroys the component"), WasDestroyed(Component));
			UnpooledSystem->MarkAsGarbage();
		});

		It("leaves no registered component created while pooling is disabled after world cleanup", [this]()
		{
			PoolEnableCVar->Set(TEXT("0"));
			UNiagaraComponent* Component = TestWorld->GetComponentPool()->CreateWorldParticleSystem(SystemA.Get(), TestWorld->GetWorld(), ENCPoolMethod::AutoRelease);
			if (!TestNotNull(TEXT("A component is created with pooling disabled"), Component))
			{
				return;
			}
			Component->RegisterComponentWithWorld(TestWorld->GetWorld());
			TestTrue(TEXT("Fixture: the component is registered with the world"), Component->IsRegistered());

			TestWorld->Destroy(false);

			TestFalse(TEXT("World cleanup unregisters the component"), Component->IsRegistered());
			TestTrue(TEXT("World cleanup destroys the component"), WasDestroyed(Component));
		});
	});
}

/**
 * PrimePool contract: priming pre-creates free components up to min(PoolPrimeSize, MaxPoolSize) in game worlds only.
 * Priming initialises the system instance, so it needs a compiled system that is ready to run and therefore a renderer.
 */
BEGIN_DEFINE_SPEC(FNiagaraComponentPoolPrimingSpec, "Niagara.Runtime.ComponentPoolPriming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> Template;
	uint32 SavedMaxPoolSize = 0;
	uint32 SavedPoolPrimeSize = 0;
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable> PoolEnableCVar;
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable> AllowPrimedPoolsCVar;
END_DEFINE_SPEC(FNiagaraComponentPoolPrimingSpec)

void FNiagaraComponentPoolPrimingSpec::Define()
{
	using namespace NiagaraComponentPoolTestsLocal;

	BeforeEach([this]()
	{
		PoolEnableCVar = MakeUnique<FNiagaraScopedConsoleVariable>(TEXT("FX.NiagaraComponentPool.Enable"), TEXT("1"));
		AllowPrimedPoolsCVar = MakeUnique<FNiagaraScopedConsoleVariable>(TEXT("fx.Niagara.AllowPrimedPools"), TEXT("1"));
		Template.Reset(LoadCompiledTemplateSystem(TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst")));
		if (TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template.IsValid()))
		{
			// Plugin content is shared with the editor: the values are restored in AfterEach.
			SavedMaxPoolSize = Template->MaxPoolSize;
			SavedPoolPrimeSize = Template->PoolPrimeSize;
			Template->MaxPoolSize = 2;
			Template->PoolPrimeSize = 3;
		}
	});

	AfterEach([this]()
	{
		if (Template.IsValid())
		{
			Template->MaxPoolSize = SavedMaxPoolSize;
			Template->PoolPrimeSize = SavedPoolPrimeSize;
			Template.Reset();
		}
		AllowPrimedPoolsCVar.Reset();
		PoolEnableCVar.Reset();
	});

	It("pre-creates min(PoolPrimeSize, MaxPoolSize) free components in a game world, and they are handed out first", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponentPool* Pool = TestWorld.GetComponentPool();
		if (!TestNotNull(TEXT("Fixture: the game world has a component pool"), Pool))
		{
			return;
		}

		Pool->PrimePool(Template.Get(), TestWorld.GetWorld());
		TestEqual(TEXT("Priming creates min(PoolPrimeSize, MaxPoolSize) free components"), CountFreeInPool(TestWorld.GetWorld(), Template.Get()), 2);

		Pool->PrimePool(Template.Get(), TestWorld.GetWorld());
		TestEqual(TEXT("Priming again does not grow a pool that is already primed"), CountFreeInPool(TestWorld.GetWorld(), Template.Get()), 2);

		TArray<UNiagaraComponent*> PrimedComponents;
		TestWorld.GetWorld()->GetWorldSettings()->GetComponents(PrimedComponents);
		PrimedComponents.RemoveAll([this](const UNiagaraComponent* Component) { return Component->GetAsset() != Template.Get() || Component->PoolingMethod != ENCPoolMethod::FreeInPool; });
		UNiagaraComponent* First = Pool->CreateWorldParticleSystem(Template.Get(), TestWorld.GetWorld(), ENCPoolMethod::ManualRelease);
		TestEqual(TEXT("A caller after priming takes a primed component"), CountFreeInPool(TestWorld.GetWorld(), Template.Get()), 1);
		if (TestNotNull(TEXT("A primed component is handed out"), First))
		{
			TestTrue(TEXT("The returned component was in the primed pool"), PrimedComponents.Contains(First));
			TestFalse(TEXT("A primed component is handed out inactive"), First->IsActive());
			TestNotNull(TEXT("A primed component retains its initialized system instance"), First->GetSystemInstanceController().Get());
		}

		TestWorld.Destroy(false);
	});

	It("does not prime the pool of a world that is not a game world", [this]()
	{
		if (!Template.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::EditorPreview, false);
		UNiagaraComponentPool* Pool = TestWorld.GetComponentPool();
		if (!TestNotNull(TEXT("Fixture: the editor preview world has a component pool"), Pool))
		{
			return;
		}

		Pool->PrimePool(Template.Get(), TestWorld.GetWorld());
		TestEqual(TEXT("Priming in a non-game world creates no free components"), CountFreeInPool(TestWorld.GetWorld(), Template.Get()), 0);

		TestWorld.Destroy(false);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
