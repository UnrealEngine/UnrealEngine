// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraEffectType.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraScalabilityState.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraWorldManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace NiagaraScalabilityCullingTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	/** One-shot burst template; the cases only need it to stay active for a few frames after activation. */
	const TCHAR* const DirectionalBurstPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst");

	constexpr float TickStep = 1.0f / 30.0f;

	/** Bound on waits for a scalability reaction; continuous updates react within a frame or two. */
	constexpr int32 MaxReactionTicks = 30;

	UNiagaraSystem* LoadPrivateTemplate(const TCHAR* Path)
	{
		UNiagaraSystem* Source = LoadCompiledTemplateSystem(Path);
		if (Source == nullptr)
		{
			return nullptr;
		}
		UNiagaraSystem* System = DuplicateObject<UNiagaraSystem>(Source, GetTransientPackage());
		System->SetFlags(RF_Transient);
		System->RequestCompile(false);
		System->WaitForCompilationComplete(true, false);
		return System->IsReadyToRun() ? System : nullptr;
	}

	UNiagaraEffectType* NewEffectType(ENiagaraScalabilityUpdateFrequency UpdateFrequency, ENiagaraCullReaction CullReaction, bool bSignificanceHandler)
	{
		UNiagaraEffectType* EffectType = NewObject<UNiagaraEffectType>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UNiagaraEffectType::StaticClass(), TEXT("NiagaraCullingTestEffectType")), RF_Transient);
		EffectType->UpdateFrequency = UpdateFrequency;
		EffectType->CullReaction = CullReaction;
		EffectType->SignificanceHandler = bSignificanceHandler ? NewObject<UNiagaraSignificanceHandlerDistance>(EffectType) : nullptr;
		// The default platform set is enabled at every quality level, so this entry is active whatever the editor previews.
		FNiagaraSystemScalabilitySettings& Entry = EffectType->SystemScalabilitySettings.Settings.AddDefaulted_GetRef();
		Entry.Clear();
		return EffectType;
	}

	/** Spawns an unpooled, non auto destroyed component that takes part in scalability. */
	UNiagaraComponent* Spawn(UWorld* World, UNiagaraSystem* System, const FVector& Location, bool bAutoActivate, bool bPreCullCheck)
	{
		return UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, Location, FRotator::ZeroRotator, FVector(1.0),
			/*bAutoDestroy*/ false, bAutoActivate, ENCPoolMethod::None, bPreCullCheck);
	}

	/**
	 * Ticks one frame at a time with a rendered view at ViewLocation. A world without player controllers takes its views from
	 * the views rendered last frame, which UWorld::Tick clears at the end of every frame, so the view is supplied again before
	 * each frame. Only the view origin matters: the cases do not use frustum culling.
	 */
	void TickWithView(FNiagaraRuntimeTestWorld& TestWorld, const FVector& ViewLocation, int32 NumTicks)
	{
		for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
		{
			FWorldCachedViewInfo& View = TestWorld.GetWorld()->CachedViewInfoRenderedLastFrame.AddDefaulted_GetRef();
			View.ViewToWorld = FTranslationMatrix(ViewLocation);
			View.ViewMatrix = FTranslationMatrix(-ViewLocation);
			View.ProjectionMatrix = FMatrix::Identity;
			View.ViewProjectionMatrix = View.ViewMatrix;
			TestWorld.Tick(TickStep, TickStep);
		}
	}

	/** A perspective view at ViewLocation looking along +X, with a near plane at 10 units, as the world would record it for a rendered frame. */
	void AddForwardView(UWorld* World, const FVector& ViewLocation)
	{
		FWorldCachedViewInfo& View = World->CachedViewInfoRenderedLastFrame.AddDefaulted_GetRef();
		View.ViewToWorld = FTranslationMatrix(ViewLocation);
		View.ViewMatrix = FTranslationMatrix(-ViewLocation) * FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		View.ProjectionMatrix = FPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.0f, 1.0f, 10.0f, 100000.0f);
		View.ViewProjectionMatrix = View.ViewMatrix * View.ProjectionMatrix;
	}

	/** Ticks one frame at a time with a rendered forward view at ViewLocation supplied before each frame. */
	void TickWithForwardView(FNiagaraRuntimeTestWorld& TestWorld, const FVector& ViewLocation, int32 NumTicks)
	{
		for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
		{
			AddForwardView(TestWorld.GetWorld(), ViewLocation);
			TestWorld.Tick(TickStep, TickStep);
		}
	}

	/** An effect type that culls by view frustum as soon as an instance is outside every view, and resumes it when it is back in one. */
	UNiagaraEffectType* NewFrustumCullingEffectType()
	{
		UNiagaraEffectType* EffectType = NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateImmediateResume, false);
		FNiagaraSystemVisibilityCullingSettings& VisibilityCulling = EffectType->SystemScalabilitySettings.Settings[0].VisibilityCulling;
		VisibilityCulling.bCullByViewFrustum = true;
		VisibilityCulling.bCullWhenNotRendered = false;
		VisibilityCulling.MaxTimeOutsideViewFrustum = 0.0f;
		return EffectType;
	}

	/**
	 * A private template with a transient effect type for the duration of the scope.
	 * The property is written through reflection rather than SetEffectType, which calls Modify and would record an editor transaction; UpdateScalability then resolves the settings as SetEffectType would.
	 */
	class FScopedEffectType
	{
	public:
		FScopedEffectType(UNiagaraSystem* InSystem, UNiagaraEffectType* EffectType)
			: System(InSystem)
			, Property(FindFProperty<FObjectProperty>(UNiagaraSystem::StaticClass(), TEXT("EffectType")))
			, SavedEffectType(InSystem->GetEffectType())
		{
			Apply(EffectType);
		}

		~FScopedEffectType()
		{
			Apply(SavedEffectType);
		}

		FScopedEffectType(const FScopedEffectType&) = delete;
		FScopedEffectType& operator=(const FScopedEffectType&) = delete;

	private:
		void Apply(UNiagaraEffectType* EffectType)
		{
			if (Property != nullptr)
			{
				Property->SetObjectPropertyValue_InContainer(System, EffectType);
				System->UpdateScalability();
			}
		}

		UNiagaraSystem* System;
		FObjectProperty* Property;
		UNiagaraEffectType* SavedEffectType;
	};
}

/**
 * FNiagaraWorldManager::GetLODDistance with explicit view points. Catches a LOD distance that is not the nearest view's,
 * which picks the wrong LOD and distance cull for split screen. Needs a world manager only, so it runs without a renderer.
 */
BEGIN_DEFINE_SPEC(FNiagaraScalabilityCullingSpec, "Niagara.Runtime.Scalability.Culling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraScalabilityCullingSpec)

void FNiagaraScalabilityCullingSpec::Define()
{
	using namespace NiagaraScalabilityCullingTestsLocal;

	Describe("GetLODDistance", [this]()
	{
		It("returns the distance to the nearest view point, and 0 without view points", [this]()
		{
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
			if (!TestNotNull(TEXT("Fixture: the test world has a Niagara world manager"), WorldManager))
			{
				return;
			}
			const FVector Location(100.0, 200.0, 300.0);
			// Offsets 3-4-0 (distance 50), 0-0-500 and 300-400-0 (distance 500) from Location; the nearest is listed second.
			const TArray<FVector> ViewPoints = { Location + FVector(0.0, 0.0, 500.0), Location + FVector(30.0, 40.0, 0.0), Location + FVector(300.0, 400.0, 0.0) };
			TestEqual(TEXT("The LOD distance is the distance to the nearest of several view points"), WorldManager->GetLODDistance(Location, ViewPoints), 50.0, 1.0e-6);
			TestEqual(TEXT("A view point at the location gives LOD distance 0"), WorldManager->GetLODDistance(Location, TArray<FVector>{ Location, Location + FVector(10.0, 0.0, 0.0) }), 0.0, 1.0e-6);
			TestEqual(TEXT("Without view points the LOD distance is 0"), WorldManager->GetLODDistance(Location, TArray<FVector>()), 0.0, 1.0e-6);

			TestWorld.Destroy(false);
		});
	});
}

/**
 * Scalability culling of components in a simulating game world, with transient effect types on the DirectionalBurst template:
 * instance-count pre-culling and culling at registration, the cull reaction (asleep, then resumed when allowed), distance
 * culling against the world's rendered views, no re-registration of a deactivating component, and the scalability state of a
 * new registration starting at the current world time. Catches effects that never cull (performance) or vanish and never
 * come back (visual). Simulation needs a renderer, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraScalabilityCullingInWorldSpec, "Niagara.Runtime.Scalability.CullingInWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> Template;
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable> DistanceCulling;
	TUniquePtr<UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable> InstanceCountCulling;
END_DEFINE_SPEC(FNiagaraScalabilityCullingInWorldSpec)

void FNiagaraScalabilityCullingInWorldSpec::Define()
{
	using namespace NiagaraScalabilityCullingTestsLocal;

	BeforeEach([this]()
	{
		DistanceCulling = MakeUnique<FNiagaraScopedConsoleVariable>(TEXT("fx.Niagara.Scalability.DistanceCulling"), TEXT("1"));
		InstanceCountCulling = MakeUnique<FNiagaraScopedConsoleVariable>(TEXT("fx.Niagara.Scalability.InstanceCountCulling"), TEXT("1"));
		TestTrue(TEXT("Fixture: distance and instance-count culling controls are available"), DistanceCulling->IsValid() && InstanceCountCulling->IsValid());
		Template.Reset(LoadPrivateTemplate(DirectionalBurstPath));
		TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template.IsValid());
		TestTrue(TEXT("Fixture: scalability culling is enabled"), FNiagaraWorldManager::GetScalabilityCullingMode() == ENiagaraScalabilityCullingMode::Enabled);
	});

	AfterEach([this]()
	{
		if (Template.IsValid())
		{
			Template->MarkAsGarbage();
		}
		Template.Reset();
		InstanceCountCulling.Reset();
		DistanceCulling.Reset();
	});

	Describe("Instance count", [this]()
	{
		It("pre-culls a spawn over the effect type's MaxInstances, and allows one again once the running instance is gone", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::SpawnOnly, ENiagaraCullReaction::Deactivate, false));
			EffectType->SystemScalabilitySettings.Settings[0].bCullMaxInstanceCount = true;
			EffectType->SystemScalabilitySettings.Settings[0].MaxInstances = 1;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* First = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestWorld.Tick(2.0f * TickStep, TickStep);
			if (!TestTrue(TEXT("Fixture: the first instance spawns and runs"), First != nullptr && First->IsActive()))
			{
				return;
			}

			UNiagaraComponent* PreCulled = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestNull(TEXT("A spawn with a pre-cull check is refused while MaxInstances (1) instances run"), PreCulled);

			UNiagaraComponent* Second = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, false, false);
			if (TestNotNull(TEXT("Fixture: a component spawned without the pre-cull check is created"), Second))
			{
				Second->Activate();
				TestFalse(TEXT("Activating a second instance over MaxInstances pre-culls it: it does not become active"), Second->IsActive());
			}

			First->DeactivateImmediate();
			TestWorld.Tick(2.0f * TickStep, TickStep);
			UNiagaraComponent* Third = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestTrue(TEXT("Once the running instance is gone a spawn under MaxInstances is allowed and runs"), Third != nullptr && Third->IsActive());

			TestWorld.Destroy(false);
		});

		It("culls the instance over MaxInstances at registration, keeps it asleep, and resumes it when a slot frees", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateImmediateResume, true));
			EffectType->SystemScalabilitySettings.Settings[0].bCullMaxInstanceCount = true;
			EffectType->SystemScalabilitySettings.Settings[0].MaxInstances = 1;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* A = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			UNiagaraComponent* B = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			if (!TestNotNull(TEXT("Fixture: component A is created"), A) || !TestNotNull(TEXT("Fixture: component B is created"), B))
			{
				return;
			}
			TestWorld.Tick(3.0f * TickStep, TickStep);

			const int32 NumActive = (A->IsActive() ? 1 : 0) + (B->IsActive() ? 1 : 0);
			TestEqual(TEXT("With MaxInstances 1 exactly one of two registered instances stays active"), NumActive, 1);
			if (NumActive != 1)
			{
				return;
			}
			UNiagaraComponent* Running = A->IsActive() ? A : B;
			UNiagaraComponent* Culled = A->IsActive() ? B : A;
			TestTrue(TEXT("An instance culled with an Asleep reaction stays registered with the scalability manager so it can resume"), Culled->IsRegisteredWithScalabilityManager());

			TestWorld.Tick(2.0f * TickStep, TickStep);
			TestTrue(TEXT("The running instance retains the occupied slot"), Running->IsActive());
			TestFalse(TEXT("The culled instance stays asleep while the slot is occupied"), Culled->IsActive());

			Running->DeactivateImmediate();
			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && !Culled->IsActive(); ++NumTicks)
			{
				TestWorld.Tick(TickStep, TickStep);
			}
			TestTrue(*FString::Printf(TEXT("The culled instance resumes within %d ticks once the running one is gone"), MaxReactionTicks), Culled->IsActive());

			TestWorld.Destroy(false);
		});
	});

	Describe("Distance", [this]()
	{
		It("culls an instance farther than MaxDistance from every rendered view, and resumes it when a view comes within range", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateImmediateResume, false));
			EffectType->SystemScalabilitySettings.Settings[0].bCullByDistance = true;
			EffectType->SystemScalabilitySettings.Settings[0].MaxDistance = 1000.0f;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			const FVector NearLocation(500.0, 0.0, 0.0);
			const FVector FarLocation(5000.0, 0.0, 0.0);
			UNiagaraComponent* Near = Spawn(TestWorld.GetWorld(), Template.Get(), NearLocation, true, false);
			UNiagaraComponent* Far = Spawn(TestWorld.GetWorld(), Template.Get(), FarLocation, true, false);
			if (!TestNotNull(TEXT("Fixture: the near component is created"), Near) || !TestNotNull(TEXT("Fixture: the far component is created"), Far))
			{
				return;
			}

			TickWithView(TestWorld, FVector::ZeroVector, 3);
			TestTrue(TEXT("An instance 500 units from the view (MaxDistance 1000) stays active"), Near->IsActive());
			TestFalse(TEXT("An instance 5000 units from the view (MaxDistance 1000) is culled"), Far->IsActive());

			// The view moves next to the far instance: the near one is now 4500 units away.
			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && !Far->IsActive(); ++NumTicks)
			{
				TickWithView(TestWorld, FarLocation, 1);
			}
			TestTrue(*FString::Printf(TEXT("A distance-culled Asleep instance resumes within %d ticks once a view is within MaxDistance"), MaxReactionTicks), Far->IsActive());
			TestFalse(TEXT("The instance the view moved away from is culled"), Near->IsActive());

			TestWorld.Destroy(false);
		});
	});

	/*
	 * View frustum culling against views with real projections. A view inside an instance's bounding sphere is within the radius
	 * of every frustum plane, so only the box can cull it. An editor world whose viewport skips rendering after a slow frame has
	 * no rendered views that frame, and treating that as no views would stop culling and keep the frames slow.
	 */
	Describe("View frustum", [this]()
	{
		It("culls an instance whose box is behind a view that is inside its bounding sphere", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewFrustumCullingEffectType());
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraScopedConsoleVariable VisibilityCulling(TEXT("fx.Niagara.Scalability.VisibilityCulling"), TEXT("1"));
			FNiagaraScopedConsoleVariable BoxTest(TEXT("fx.Niagara.Scalability.ViewCullingBoxTest"), TEXT("1"));
			TestTrue(TEXT("Fixture: the visibility culling and box test controls are available"), VisibilityCulling.IsValid() && BoxTest.IsValid());
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			// A thin box 20 units deep and 400 wide: its sphere (radius ~283) holds a view 50 units in front of the box's centre.
			const FBox LocalBounds(FVector(-10.0, -200.0, -200.0), FVector(10.0, 200.0, 200.0));
			UNiagaraComponent* Behind = Spawn(TestWorld.GetWorld(), Template.Get(), FVector(-50.0, 0.0, 0.0), true, false);
			UNiagaraComponent* InFront = Spawn(TestWorld.GetWorld(), Template.Get(), FVector(50.0, 0.0, 0.0), true, false);
			if (!TestNotNull(TEXT("Fixture: the component behind the view is created"), Behind) || !TestNotNull(TEXT("Fixture: the component in front of the view is created"), InFront))
			{
				return;
			}
			Behind->SetSystemFixedBounds(LocalBounds);
			InFront->SetSystemFixedBounds(LocalBounds);
			if (!TestTrue(TEXT("Fixture: both components are active before any view is rendered"), Behind->IsActive() && InFront->IsActive()))
			{
				return;
			}

			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && Behind->IsActive(); ++NumTicks)
			{
				TickWithForwardView(TestWorld, FVector::ZeroVector, 1);
			}
			TestFalse(*FString::Printf(TEXT("An instance whose box is wholly behind the view is culled within %d ticks, though the view is inside its sphere"), MaxReactionTicks), Behind->IsActive());
			TestTrue(TEXT("An instance whose box is in front of the view stays active"), InFront->IsActive());

			TestWorld.Destroy(false);
		});

		It("keeps culling an editor world's instances by the views last rendered while no view is rendered", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewFrustumCullingEffectType());
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraScopedConsoleVariable VisibilityCulling(TEXT("fx.Niagara.Scalability.VisibilityCulling"), TEXT("1"));
			FNiagaraScopedConsoleVariable ViewHold(TEXT("fx.Niagara.Scalability.EditorViewHoldSeconds"), TEXT("60"));
			TestTrue(TEXT("Fixture: the visibility culling and editor view hold controls are available"), VisibilityCulling.IsValid() && ViewHold.IsValid());
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Editor, false);

			UNiagaraComponent* Behind = Spawn(TestWorld.GetWorld(), Template.Get(), FVector(-5000.0, 0.0, 0.0), true, false);
			if (!TestNotNull(TEXT("Fixture: the component behind the view is created"), Behind))
			{
				return;
			}
			Behind->SetSystemFixedBounds(FBox(FVector(-100.0), FVector(100.0)));
			if (!TestTrue(TEXT("Fixture: the component is active before any view is rendered"), Behind->IsActive()))
			{
				return;
			}

			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && Behind->IsActive(); ++NumTicks)
			{
				TickWithForwardView(TestWorld, FVector::ZeroVector, 1);
			}
			if (!TestFalse(TEXT("Fixture: an instance 5000 units behind the view is culled"), Behind->IsActive()))
			{
				return;
			}

			TestWorld.Tick(10.0f * TickStep, TickStep);
			TestFalse(TEXT("While no view is rendered the editor world keeps culling by the views last rendered"), Behind->IsActive());

			ViewHold.Set(TEXT("0"));
			NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && !Behind->IsActive(); ++NumTicks)
			{
				TestWorld.Tick(TickStep, TickStep);
			}
			TestTrue(*FString::Printf(TEXT("With no view hold a frame without rendered views resumes the instance within %d ticks"), MaxReactionTicks), Behind->IsActive());

			TestWorld.Destroy(false);
		});
	});

	Describe("Pause reaction", [this]()
	{
		It("pauses a distance-culled instance with a Pause reaction, keeping it active, and unpauses it when a view comes within range", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::PauseResume, false));
			EffectType->SystemScalabilitySettings.Settings[0].bCullByDistance = true;
			EffectType->SystemScalabilitySettings.Settings[0].MaxDistance = 1000.0f;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			const FVector FarLocation(5000.0, 0.0, 0.0);
			UNiagaraComponent* Far = Spawn(TestWorld.GetWorld(), Template.Get(), FarLocation, true, false);
			if (!TestNotNull(TEXT("Fixture: the component is created"), Far))
			{
				return;
			}
			auto GetInstance = [Far]() -> FNiagaraSystemInstance*
			{
				FNiagaraSystemInstanceControllerPtr Controller = Far->GetSystemInstanceController();
				return Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
			};

			TickWithView(TestWorld, FVector::ZeroVector, 3);
			TestTrue(TEXT("A Pause reaction keeps a culled instance's component active"), Far->IsActive());
			FNiagaraSystemInstance* Instance = GetInstance();
			if (!TestNotNull(TEXT("A Pause reaction keeps the culled instance"), Instance))
			{
				return;
			}
			TestTrue(TEXT("An instance 5000 units from the view (MaxDistance 1000) is paused"), Instance->IsPaused());
			const float AgeWhilePaused = Instance->GetAge();
			TickWithView(TestWorld, FVector::ZeroVector, 3);
			Instance = GetInstance();
			TestTrue(TEXT("A paused culled instance does not age"), Instance != nullptr && Instance->GetAge() == AgeWhilePaused);

			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && GetInstance() != nullptr && GetInstance()->IsPaused(); ++NumTicks)
			{
				TickWithView(TestWorld, FarLocation, 1);
			}
			Instance = GetInstance();
			if (!TestNotNull(TEXT("The instance survives the pause"), Instance))
			{
				return;
			}
			TestFalse(*FString::Printf(TEXT("A paused instance unpauses within %d ticks once a view is within MaxDistance"), MaxReactionTicks), Instance->IsPaused());
			TickWithView(TestWorld, FarLocation, 2);
			Instance = GetInstance();
			TestTrue(TEXT("An unpaused instance ages again"), Instance != nullptr && Instance->GetAge() > AgeWhilePaused);

			TestWorld.Destroy(false);
		});
	});

	Describe("Registration", [this]()
	{
		It("does not re-register a deactivating component with the scalability manager", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateResume, true));
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* Component = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			TestWorld.Tick(2.0f * TickStep, TickStep);
			if (Component == nullptr)
			{
				AddError(TEXT("Fixture: spawning the scalability component failed"));
				return;
			}
			if (!TestTrue(TEXT("Fixture: the active component is registered with the scalability manager"), Component->IsRegisteredWithScalabilityManager()))
			{
				return;
			}

			Component->Deactivate();
			if (!TestTrue(TEXT("Fixture: right after Deactivate the component is still active while its particles finish"), Component->IsActive()))
			{
				return;
			}
			TestFalse(TEXT("Deactivate unregisters the component from the scalability manager"), Component->IsRegisteredWithScalabilityManager());

			// Re-enabling scalability registers active components; a deactivating one must stay off the manager, or a cull and
			// resume would reactivate the effect the caller stopped.
			Component->SetAllowScalability(false);
			Component->SetAllowScalability(true);
			TestFalse(TEXT("Re-enabling scalability does not re-register a deactivating component"), Component->IsRegisteredWithScalabilityManager());

			TestWorld.Destroy(false);
		});

#if WITH_NIAGARA_DEBUGGER
		It("starts a new registration's scalability state at the current world time", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateResume, true));
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
			TestWorld.Tick(15.0f * TickStep, TickStep);
			const double WorldTime = TestWorld.GetWorld()->GetTimeSeconds();
			if (!TestTrue(TEXT("Fixture: world time has advanced past 0"), WorldTime > 0.1))
			{
				return;
			}

			UNiagaraComponent* Component = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			if (Component == nullptr)
			{
				AddError(TEXT("Fixture: spawning the scalability component failed"));
				return;
			}
			if (!TestTrue(TEXT("Fixture: the active component is registered with the scalability manager"), Component->IsRegisteredWithScalabilityManager()))
			{
				return;
			}
			// The component caches the state the manager gives a new registration; a state starting at time 0 would make
			// time-based visibility culling treat the effect as unseen since the world began.
			TestEqual(TEXT("A new registration's last visible time is the current world time"), Component->DebugCachedScalabilityState.LastVisibleTime, float(WorldTime), 1.0e-3f);

			TestWorld.Destroy(false);
		});
#endif
	});

	/*
	 * Per-system instance limits (bCullPerSystemMaxInstanceCount with MaxSystemInstances). The effect type's own limit is
	 * switched off in every case so that only the per-system count can cull. A second template sharing the same effect type
	 * shows that the limit counts instances of one system, not of the effect type.
	 */
	Describe("Per-system instance count", [this]()
	{
		static const TCHAR* const RadialBurstPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst");

		It("pre-culls a spawn over the system's MaxSystemInstances, while another system of the same effect type still spawns", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraSystem> OtherSystem(LoadPrivateTemplate(RadialBurstPath));
			if (!TestTrue(TEXT("Fixture: the RadialBurst template loads, compiles and is ready to run"), OtherSystem.IsValid()))
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::SpawnOnly, ENiagaraCullReaction::Deactivate, false));
			FNiagaraSystemScalabilitySettings& Settings = EffectType->SystemScalabilitySettings.Settings[0];
			Settings.bCullMaxInstanceCount = false;
			Settings.MaxInstances = 0;
			Settings.bCullPerSystemMaxInstanceCount = true;
			Settings.MaxSystemInstances = 1;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			FScopedEffectType ScopedOtherEffectType(OtherSystem.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: both templates use the test effect type"), Template->GetEffectType() == EffectType.Get() && OtherSystem->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* First = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestWorld.Tick(2.0f * TickStep, TickStep);
			if (!TestTrue(TEXT("Fixture: the first instance spawns and runs"), First != nullptr && First->IsActive()))
			{
				return;
			}

			UNiagaraComponent* PreCulled = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestNull(TEXT("A spawn with a pre-cull check is refused while MaxSystemInstances (1) instances of the system run"), PreCulled);

			UNiagaraComponent* Second = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, false, false);
			if (TestNotNull(TEXT("Fixture: a component spawned without the pre-cull check is created"), Second))
			{
				Second->Activate();
				TestFalse(TEXT("Activating a second instance of the system over MaxSystemInstances pre-culls it: it does not become active"), Second->IsActive());
			}

			UNiagaraComponent* Other = Spawn(TestWorld.GetWorld(), OtherSystem.Get(), FVector::ZeroVector, true, true);
			TestTrue(TEXT("A spawn of another system with the same effect type is not pre-culled: the limit counts one system's instances"), Other != nullptr && Other->IsActive());

			First->DeactivateImmediate();
			TestWorld.Tick(2.0f * TickStep, TickStep);
			UNiagaraComponent* Third = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestTrue(TEXT("Once the system's running instance is gone a spawn under MaxSystemInstances is allowed and runs"), Third != nullptr && Third->IsActive());

			TestWorld.Destroy(false);
		});

		It("does not pre-cull by MaxSystemInstances when bCullPerSystemMaxInstanceCount is off", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::SpawnOnly, ENiagaraCullReaction::Deactivate, false));
			FNiagaraSystemScalabilitySettings& Settings = EffectType->SystemScalabilitySettings.Settings[0];
			Settings.bCullMaxInstanceCount = false;
			Settings.bCullPerSystemMaxInstanceCount = false;
			Settings.MaxSystemInstances = 1;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: the template uses the test effect type"), Template->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* First = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestWorld.Tick(2.0f * TickStep, TickStep);
			if (!TestTrue(TEXT("Fixture: the first instance spawns and runs"), First != nullptr && First->IsActive()))
			{
				return;
			}
			UNiagaraComponent* Second = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, true);
			TestTrue(TEXT("With the per-system flag off a second instance over MaxSystemInstances (1) spawns and runs"), Second != nullptr && Second->IsActive());

			TestWorld.Destroy(false);
		});

		It("culls the system's instance over MaxSystemInstances at registration, keeps it asleep, and resumes it when a slot frees", [this]()
		{
			if (!Template.IsValid())
			{
				return;
			}
			TStrongObjectPtr<UNiagaraSystem> OtherSystem(LoadPrivateTemplate(RadialBurstPath));
			if (!TestTrue(TEXT("Fixture: the RadialBurst template loads, compiles and is ready to run"), OtherSystem.IsValid()))
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType(ENiagaraScalabilityUpdateFrequency::Continuous, ENiagaraCullReaction::DeactivateImmediateResume, true));
			FNiagaraSystemScalabilitySettings& Settings = EffectType->SystemScalabilitySettings.Settings[0];
			Settings.bCullMaxInstanceCount = false;
			Settings.MaxInstances = 0;
			Settings.bCullPerSystemMaxInstanceCount = true;
			Settings.MaxSystemInstances = 1;
			FScopedEffectType ScopedEffectType(Template.Get(), EffectType.Get());
			FScopedEffectType ScopedOtherEffectType(OtherSystem.Get(), EffectType.Get());
			if (!TestTrue(TEXT("Fixture: both templates use the test effect type"), Template->GetEffectType() == EffectType.Get() && OtherSystem->GetEffectType() == EffectType.Get()))
			{
				return;
			}
			FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);

			UNiagaraComponent* A = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			UNiagaraComponent* B = Spawn(TestWorld.GetWorld(), Template.Get(), FVector::ZeroVector, true, false);
			UNiagaraComponent* Other = Spawn(TestWorld.GetWorld(), OtherSystem.Get(), FVector::ZeroVector, true, false);
			if (!TestNotNull(TEXT("Fixture: component A is created"), A) || !TestNotNull(TEXT("Fixture: component B is created"), B)
				|| !TestNotNull(TEXT("Fixture: the other system's component is created"), Other))
			{
				return;
			}
			TestWorld.Tick(3.0f * TickStep, TickStep);

			const int32 NumActive = (A->IsActive() ? 1 : 0) + (B->IsActive() ? 1 : 0);
			TestEqual(TEXT("With MaxSystemInstances 1 exactly one of two registered instances of the system stays active"), NumActive, 1);
			TestTrue(TEXT("Another system with the same effect type is not culled by the first system's count"), Other->IsActive());
			if (NumActive != 1)
			{
				return;
			}
			UNiagaraComponent* Running = A->IsActive() ? A : B;
			UNiagaraComponent* Culled = A->IsActive() ? B : A;
			TestTrue(TEXT("An instance culled with an Asleep reaction stays registered with the scalability manager so it can resume"), Culled->IsRegisteredWithScalabilityManager());

			TestWorld.Tick(2.0f * TickStep, TickStep);
			TestTrue(TEXT("The running instance retains the occupied slot"), Running->IsActive());
			TestFalse(TEXT("The culled instance stays asleep while the slot is occupied"), Culled->IsActive());

			Running->DeactivateImmediate();
			int32 NumTicks = 0;
			for (; NumTicks < MaxReactionTicks && !Culled->IsActive(); ++NumTicks)
			{
				TestWorld.Tick(TickStep, TickStep);
			}
			TestTrue(*FString::Printf(TEXT("The culled instance resumes within %d ticks once the system's running instance is gone"), MaxReactionTicks), Culled->IsActive());

			TestWorld.Destroy(false);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
