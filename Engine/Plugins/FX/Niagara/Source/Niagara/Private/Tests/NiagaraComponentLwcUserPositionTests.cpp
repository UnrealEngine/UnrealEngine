// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "NiagaraComponent.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraParameterStore.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraComponentLwcUserPositionTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	const FName PositionName(TEXT("TestPosition"));

	/** Tile A is the origin tile; tile B is two tiles along X, where the user position sits 100 units from the tile's origin. */
	const FVector TileALocation(0.0, 0.0, 0.0);
	const FVector TileBLocation(2.0 * UE_LWC_RENDER_TILE_SIZE, 0.0, 0.0);
	const FVector UserPositionWorld(2.0 * UE_LWC_RENDER_TILE_SIZE + 100.0, 50.0, 25.0);

	/** Far below the 2 * tile size gap between the two resolutions, and above float rounding at 2 * tile size. */
	constexpr float Tolerance = 1.0f;

	/** The simulation-space value the override store hands the simulation, which ResolvePositions writes. */
	TOptional<FVector3f> ReadResolvedPosition(const UNiagaraComponent& Component)
	{
		const FNiagaraVariableBase Variable(FNiagaraTypeDefinition::GetPositionDef(), FName(*(TEXT("User.") + PositionName.ToString())));
		const TOptional<FNiagaraPosition> Value = Component.GetOverrideParameters().GetParameterOptionalValue<FNiagaraPosition>(Variable);
		return Value.IsSet() ? TOptional<FVector3f>(Value.GetValue()) : TOptional<FVector3f>();
	}

	TOptional<FVector3f> ReadInstanceLwcTile(const UNiagaraComponent& Component)
	{
		const FNiagaraSystemInstanceControllerConstPtr Controller = Component.GetSystemInstanceController();
		const FNiagaraSystemInstance* SystemInstance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
		return SystemInstance ? TOptional<FVector3f>(SystemInstance->GetLWCTile()) : TOptional<FVector3f>();
	}
}

/**
 * A position user parameter is stored in world space and resolved into the instance's LWC tile space by
 * FNiagaraParameterStore::ResolvePositions, which only does work while the store's position data is dirty. A component
 * keeps its override store across system instances, resets and rebases, so whenever the instance lands on a new tile the
 * store has to be resolved again, or the simulation keeps a value relative to the previous tile.
 *
 * Simulation needs a renderer, so the spec is NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraComponentLwcUserPositionSpec, "Niagara.Runtime.Component.LwcUserPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> Template;
	/** Set when a case exposed the test position on the shared template, so AfterEach removes it again. */
	bool bExposedTestPosition = false;

	/** Registers an inactive component on tile A, sets the user position, activates it and checks the tile A resolution. */
	UNiagaraComponent* ActivateOnTileA(UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld& TestWorld);
	/** Checks the resolution after the instance moved to tile B. */
	void TestResolvedOnTileB(const UNiagaraComponent& Component, const FString& How);
END_DEFINE_SPEC(FNiagaraComponentLwcUserPositionSpec)

UNiagaraComponent* FNiagaraComponentLwcUserPositionSpec::ActivateOnTileA(UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld& TestWorld)
{
	using namespace NiagaraComponentLwcUserPositionTestsLocal;

	UWorld* World = TestWorld.GetWorld();
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(World->GetWorldSettings(), NAME_None, RF_Transient);
	Component->SetAutoActivate(false);
	Component->SetAsset(Template.Get());
	Component->SetWorldLocation(TileALocation);
	Component->RegisterComponentWithWorld(World);

	// No instance yet, so this writes the override store directly and marks its position data dirty.
	Component->SetVariablePosition(PositionName, UserPositionWorld);
	Component->Activate(true);
	TestWorld.Tick(1.0f / 60.0f);

	const TOptional<FVector3f> Tile = ReadInstanceLwcTile(*Component);
	if (TestTrue(TEXT("Fixture: the component has a system instance on tile A"), Tile.IsSet()))
	{
		TestTrue(TEXT("Fixture: the instance is on tile A"), Tile.GetValue().Equals(FVector3f(FLargeWorldRenderScalar::GetTileFor(TileALocation))));
	}

	const TOptional<FVector3f> Resolved = ReadResolvedPosition(*Component);
	if (TestTrue(TEXT("Fixture: the override store has the user position"), Resolved.IsSet()))
	{
		const FVector3f Expected(UserPositionWorld - TileALocation);
		TestTrue(FString::Printf(TEXT("On tile A the user position resolves relative to tile A (expected %s, got %s)"), *Expected.ToString(), *Resolved.GetValue().ToString()),
			Resolved.GetValue().Equals(Expected, Tolerance));
	}
	return Component;
}

void FNiagaraComponentLwcUserPositionSpec::TestResolvedOnTileB(const UNiagaraComponent& Component, const FString& How)
{
	using namespace NiagaraComponentLwcUserPositionTestsLocal;

	const FVector3f TileB(FLargeWorldRenderScalar::GetTileFor(TileBLocation));
	const TOptional<FVector3f> Tile = ReadInstanceLwcTile(Component);
	if (!TestTrue(How + TEXT(": the component has a system instance"), Tile.IsSet())
		|| !TestTrue(How + TEXT(": the instance moved to tile B"), Tile.GetValue().Equals(TileB)))
	{
		return;
	}

	const TOptional<FVector3f> Resolved = ReadResolvedPosition(Component);
	if (TestTrue(How + TEXT(": the override store still has the user position"), Resolved.IsSet()))
	{
		const FVector3f Expected(UserPositionWorld - FVector(TileB) * UE_LWC_RENDER_TILE_SIZE);
		const FVector3f StaleTileA(UserPositionWorld - TileALocation);
		TestTrue(FString::Printf(TEXT("%s: the user position resolves relative to tile B (expected %s, got %s%s)"),
			*How, *Expected.ToString(), *Resolved.GetValue().ToString(), Resolved.GetValue().Equals(StaleTileA, Tolerance) ? TEXT(", the tile A value") : TEXT("")),
			Resolved.GetValue().Equals(Expected, Tolerance));
	}
}

void FNiagaraComponentLwcUserPositionSpec::Define()
{
	using namespace NiagaraComponentLwcUserPositionTestsLocal;

	BeforeEach([this]()
	{
		Template.Reset(LoadCompiledTemplateSystem(TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst")));
		if (TestTrue(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template.IsValid()))
		{
			TestTrue(TEXT("Fixture: the template supports large world coordinates"), Template->SupportsLargeWorldCoordinates());
		}
	});

	AfterEach([this]()
	{
		if (bExposedTestPosition && Template.IsValid())
		{
			Template->GetExposedParameters().RemoveParameter(FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), FName(*(TEXT("User.") + PositionName.ToString()))));
		}
		bExposedTestPosition = false;
		Template.Reset();
	});

	It("resolves a user position against the new tile when the component creates a new system instance there", [this]()
	{
		if (!Template.IsValid() || !Template->SupportsLargeWorldCoordinates())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = ActivateOnTileA(TestWorld);

		// The path through UNiagaraComponent::InitializeSystem, which marks the store's parameters dirty but not its positions.
		Component->DestroyInstance();
		Component->SetWorldLocation(TileBLocation);
		Component->Activate(true);
		TestWorld.Tick(1.0f / 60.0f);
		TestResolvedOnTileB(*Component, TEXT("New instance on tile B"));

		Component->DestroyComponent();
		TestWorld.Destroy(false);
	});

	It("resolves a user position against the new tile when the instance is reset there, as on reuse from the pool", [this]()
	{
		if (!Template.IsValid() || !Template->SupportsLargeWorldCoordinates())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = ActivateOnTileA(TestWorld);

		// Deactivated before moving, so the active tile rebase never runs; the reset on activation recomputes the tile.
		Component->DeactivateImmediate();
		Component->SetWorldLocation(TileBLocation);
		Component->Activate(true);
		TestWorld.Tick(1.0f / 60.0f);
		TestResolvedOnTileB(*Component, TEXT("Reset on tile B"));

		Component->DestroyComponent();
		TestWorld.Destroy(false);
	});

	It("resolves a user position against the new tile when an active instance rebases there, within the same tick", [this]()
	{
		if (!Template.IsValid() || !Template->SupportsLargeWorldCoordinates())
		{
			return;
		}
		if (Template->GetLargeWorldCoordinateTileUpdateMode() != ENiagaraLwcTileUpdateMode::Rebase)
		{
			AddInfo(TEXT("Skipped: the template does not use the Rebase tile update mode"));
			return;
		}
		// Moving two tiles while active meets this threshold, so the simulation's game thread tick rebases the instance after
		// the instance has already resolved this tick's parameters. One tick, so a resolve deferred to the next tick would
		// still read the tile A value.
		FNiagaraScopedConsoleVariable TileRecacheCVar(TEXT("fx.LWCTileRecache"), TEXT("2"));
		if (!TestTrue(TEXT("Fixture: fx.LWCTileRecache exists"), TileRecacheCVar.IsValid()))
		{
			return;
		}

		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = ActivateOnTileA(TestWorld);

		Component->SetWorldLocation(TileBLocation);
		TestWorld.Tick(1.0f / 60.0f);
		TestResolvedOnTileB(*Component, TEXT("Rebase to tile B"));

		Component->DestroyComponent();
		TestWorld.Destroy(false);
	});

	It("resolves the asset's default user position, not the previous user's, when a component is reused from the pool", [this]()
	{
		if (!Template.IsValid() || !Template->SupportsLargeWorldCoordinates())
		{
			return;
		}

		// The pool resets user parameters to the asset's, so the asset has to expose the parameter. Plugin content is shared
		// with the editor: AfterEach removes it again.
		const FNiagaraVariableBase UserVariable(FNiagaraTypeDefinition::GetPositionDef(), FName(*(TEXT("User.") + PositionName.ToString())));
		FNiagaraUserRedirectionParameterStore& ExposedParameters = Template->GetExposedParameters();
		if (!TestEqual(TEXT("Fixture: the template does not already expose the test position"), ExposedParameters.IndexOf(UserVariable), int32(INDEX_NONE)))
		{
			return;
		}
		const FVector AssetDefaultPosition(10.0, 20.0, 30.0);
		ExposedParameters.SetPositionParameterValue(AssetDefaultPosition, PositionName, true);
		bExposedTestPosition = true;
		if (!TestTrue(TEXT("Fixture: the template is still ready to run with the exposed position"), Template->IsReadyToRun()))
		{
			return;
		}

		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraComponent* Component = ActivateOnTileA(TestWorld);

		// What the pool does between users, on the origin tile, so no tile change is involved.
		Component->DeactivateImmediate();
		Component->OnPooledReuse(TestWorld.GetWorld());
		Component->Activate(true);
		TestWorld.Tick(1.0f / 60.0f);

		const TOptional<FVector3f> Resolved = ReadResolvedPosition(*Component);
		if (TestTrue(TEXT("Pool reuse: the override store still has the user position"), Resolved.IsSet()))
		{
			const FVector3f Expected(AssetDefaultPosition - TileALocation);
			const FVector3f PreviousUser(UserPositionWorld - TileALocation);
			TestTrue(FString::Printf(TEXT("Pool reuse: the user position resolves to the asset default (expected %s, got %s%s)"),
				*Expected.ToString(), *Resolved.GetValue().ToString(), Resolved.GetValue().Equals(PreviousUser, Tolerance) ? TEXT(", the previous user's value") : TEXT("")),
				Resolved.GetValue().Equals(Expected, Tolerance));
		}

		Component->DestroyComponent();
		TestWorld.Destroy(false);
	});

	It("spawns at the user position, not between the two tiles, when an interpolated emitter rebases", [this]()
	{
		// EngineTest content: its one CPU emitter spawns continuously in Interpolation mode and sets Particles.Position from
		// User.SpawnPosition, so particles spawned on the rebase tick blend the parameter's previous frame copy with its current one.
		UNiagaraSystem* InterpolatedSystem = LoadCompiledTemplateSystem(TEXT("/Game/Effects/ParticleSystems/Niagara/LWC/NS_LwcInterpolatedUserPosition.NS_LwcInterpolatedUserPosition"));
		if (InterpolatedSystem == nullptr)
		{
			AddInfo(TEXT("Skipped: NS_LwcInterpolatedUserPosition is EngineTest content and is not in this project, or does not compile"));
			return;
		}
		if (!TestTrue(TEXT("Fixture: the system supports large world coordinates"), InterpolatedSystem->SupportsLargeWorldCoordinates())
			|| !TestEqual(TEXT("Fixture: the system rebases instead of resetting"), InterpolatedSystem->GetLargeWorldCoordinateTileUpdateMode(), ENiagaraLwcTileUpdateMode::Rebase))
		{
			return;
		}

		FNiagaraScopedConsoleVariable TileRecacheCVar(TEXT("fx.LWCTileRecache"), TEXT("2"));
		if (!TestTrue(TEXT("Fixture: fx.LWCTileRecache exists"), TileRecacheCVar.IsValid()))
		{
			return;
		}

		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UWorld* World = TestWorld.GetWorld();
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>(World->GetWorldSettings(), NAME_None, RF_Transient);
		Component->SetAutoActivate(false);
		Component->SetAsset(InterpolatedSystem);
		Component->SetWorldLocation(TileALocation);
		Component->RegisterComponentWithWorld(World);
		Component->SetVariablePosition(TEXT("SpawnPosition"), UserPositionWorld);
		Component->Activate(true);

		// Several ticks so the rebase tick has both older particles, which the rebase shifts, and new ones from interpolated spawn
		TestWorld.Tick(5.0f / 60.0f);

		auto ReadParticlePositions = [Component]()
		{
			TArray<FVector3f> Positions;
			const FNiagaraSystemInstanceControllerConstPtr Controller = Component->GetSystemInstanceController();
			const FNiagaraSystemInstance* SystemInstance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
			if (SystemInstance == nullptr || SystemInstance->GetEmitters().Num() != 1)
			{
				return Positions;
			}
			const FNiagaraDataSet& ParticleData = SystemInstance->GetEmitters()[0]->GetParticleData();
			const FNiagaraDataBuffer* CurrentData = ParticleData.GetCurrentData();
			if (CurrentData == nullptr)
			{
				return Positions;
			}
			const FNiagaraDataSetReaderFloat<FNiagaraPosition> PositionReader = FNiagaraDataSetAccessor<FNiagaraPosition>::CreateReader(ParticleData, TEXT("Position"));
			for (uint32 ParticleIndex = 0; ParticleIndex < CurrentData->GetNumInstances(); ++ParticleIndex)
			{
				Positions.Add(PositionReader.GetSafe(ParticleIndex, FNiagaraPosition()));
			}
			return Positions;
		};

		auto TestAllAt = [this](const TArray<FVector3f>& Positions, const FVector3f& Expected, const FString& What)
		{
			float MaxError = 0.0f;
			int32 NumOff = 0;
			for (const FVector3f& Position : Positions)
			{
				const float Error = (Position - Expected).GetAbsMax();
				MaxError = FMath::Max(MaxError, Error);
				NumOff += Error > Tolerance ? 1 : 0;
			}
			TestTrue(FString::Printf(TEXT("%s: %d particle(s), %d away from %s, largest error %.1f"), *What, Positions.Num(), NumOff, *Expected.ToString(), MaxError),
				Positions.Num() > 0 && NumOff == 0);
		};

		TestAllAt(ReadParticlePositions(), FVector3f(UserPositionWorld - TileALocation), TEXT("Fixture: on tile A, every particle is at the user position"));

		Component->SetWorldLocation(TileBLocation);
		TestWorld.Tick(1.0f / 60.0f);

		const FVector3f TileB(FLargeWorldRenderScalar::GetTileFor(TileBLocation));
		TestAllAt(ReadParticlePositions(), FVector3f(UserPositionWorld - FVector(TileB) * UE_LWC_RENDER_TILE_SIZE), TEXT("Rebase to tile B"));

		Component->DestroyComponent();
		TestWorld.Destroy(false);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
