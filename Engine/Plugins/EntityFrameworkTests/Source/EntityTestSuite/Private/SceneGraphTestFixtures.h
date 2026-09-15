// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "MeshEntityComponent.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Templates/Casts.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

/** Shared pieces for the SceneGraph automation tests that need a game world without loading a map. */
namespace SceneGraphTestFixtures
{

/** Not smoke tests: those can run during engine pre-init, before UWorld::CreateWorld is safe to call. */
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Prebuilt engine asset, resolving to a real UStaticMesh so a mesh_component picks the static mesh implementation. */
constexpr const TCHAR* CubeMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");

/** Scoped override of a boolean console variable, restored on destruction. */
struct FScopedBoolCVar
{
	explicit FScopedBoolCVar(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		// ensureAlways rather than ensure: a plain ensure fires once per call site per process.
		// After the first failure every later test would silently run against the ambient value instead of the path it means to pin.
		ensureAlwaysMsgf(Variable != nullptr, TEXT("Console variable '%s' does not exist; the scoped override would silently no-op"), InName);
		if (Variable)
		{
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);

			// Set is ignored when the variable was last set at a higher priority (command line, ini, device profile).
			ensureAlwaysMsgf(Variable->GetBool() == bValue
				, TEXT("Console variable '%s' did not take the override; it is set at a higher priority"), InName);
		}
	}

	~FScopedBoolCVar()
	{
		if (Variable)
		{
			// Deliberately SetByCode, not the original priority.
			// The override above already raised the variable to SetByCode, so a lower-priority restore is rejected and the test value leaks into every later test.
			// The cost is that this variable stays at SetByCode for the rest of the process.
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bSavedValue = false;
};

/**
 * A minimal game world whose SceneGraph simulation entity and Mass entity manager mirror the runtime setup, without loading a map.
 * Much lighter than the Verse Scene Graph smoke test map.
 */
struct FSceneGraphGameWorldFixture
{
	/** Creates the test world and resolves the root simulation entity and the Mass entity manager; returns false (and reports an error) on failure. */
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::Game))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}

		UWorld* World = WorldWrapper.GetTestWorld();
		USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
		if (!SimulationSubsystem || !SimulationSubsystem->GetOrCreateSimulationEntityActor())
		{
			Test.AddError(TEXT("The test world has no simulation entity actor"));
			return false;
		}
		RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
		if (!RootEntity)
		{
			Test.AddError(TEXT("The test world has no root simulation entity"));
			return false;
		}

		UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
		if (!EntitySubsystem)
		{
			Test.AddError(TEXT("The test world has no Mass entity subsystem"));
			return false;
		}
		EntityManager = &EntitySubsystem->GetMutableEntityManager();
		return true;
	}

	/**
	 * Creates a detached child carrying a transform.
	 * A detached entity is uninitialized, so its components pick their presentation path at scene entry,
	 * under the console state the test has set by then.
	 */
	verse::entity* CreateDetachedChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = RootEntity->CreateEntityNative<verse::entity>();
		if (!Child || !Child->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}
		Child->GetOrCreateComponentByType<verse::transform_component>();
		return Child;
	}

	/** CreateDetachedChild plus one component of the requested class on it. */
	template <typename TComponent>
	TComponent* CreateDetachedChildWith(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		OutChild = CreateDetachedChild(Test);
		if (!OutChild)
		{
			return nullptr;
		}
		TComponent* Component = OutChild->GetOrCreateComponentByType<TComponent>();
		if (!Component)
		{
			Test.AddError(TEXT("Failed to add the component to the detached child"));
		}
		return Component;
	}

	/**
	 * CreateDetachedChildWith a mesh_component bound to the engine cube.
	 * Everything staged on the component until the caller adds the child to the scene is visible to the implementation.
	 * That window is what the custom primitive data flow depends on.
	 * Returns nullptr, after reporting, when the child, the component, or the mesh asset could not be set up.
	 */
	verse::mesh_component* CreateDetachedMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		verse::mesh_component* MeshComponent = CreateDetachedChildWith<verse::mesh_component>(Test, OutChild);
		if (!MeshComponent)
		{
			return nullptr;
		}

		verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(CubeMeshAssetPath);
		MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

		// The implementation factory is keyed on the asset class: only an asset resolving to a UStaticMesh selects one.
		if (!Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
		{
			Test.AddError(FString::Printf(TEXT("Failed to resolve '%s' as a static mesh"), CubeMeshAssetPath));
			return nullptr;
		}
		return MeshComponent;
	}

	int32 CountActors() const
	{
		int32 Count = 0;
		for (TActorIterator<AActor> It(WorldWrapper.GetTestWorld()); It; ++It)
		{
			++Count;
		}
		return Count;
	}

	// Mass representation for SceneGraph entities is target-dependent; force it on for the test duration.
	FScopedBoolCVar EnableMassEntities{TEXT("SceneGraph.CreateMassEntity"), true};
	// FTestWorldWrapper destroys the world context before the world, so the simulation entity actor teardown would log "UWorld::DestroyActor: World has no context".
	// Skipping it is safe here: each test world lives in a uniquely named transient package.
	// The deterministic actor name therefore cannot clash before the world is garbage collected.
	FScopedBoolCVar SkipSimulationActorDestroyOnCleanup{TEXT("SceneGraph.DestroySimulationEntityActorOnWorldCleanup"), false};
	FTestWorldWrapper WorldWrapper;
	verse::simulation_entity* RootEntity = nullptr;
	FMassEntityManager* EntityManager = nullptr;
};

} // namespace SceneGraphTestFixtures

#endif // WITH_DEV_AUTOMATION_TESTS
