// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Mass/Processor.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSubsystemBase.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "StructUtils/StructView.h"
#include "Templates/Casts.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

#include <type_traits>

/** Shared pieces for the SceneGraph automation tests that need a game world without loading a map. */
namespace SceneGraphTestFixtures
{

/** Not smoke tests: those can run during engine pre-init, before UWorld::CreateWorld is safe to call. */
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
/** Only the editor context can produce an editor-type world. */
constexpr EAutomationTestFlags EditorWorldTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** Prebuilt engine assets, resolving to real UStaticMesh objects so a mesh_component picks the static mesh implementation. */
constexpr const TCHAR* CubeMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");
constexpr const TCHAR* SphereMeshAssetPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");

/**
 * Binds a static mesh asset to a mesh_component, so it picks the static mesh implementation at scene entry.
 * Returns false, after reporting, when the asset does not resolve to a static mesh.
 */
inline bool BindStaticMesh(FAutomationTestBase& Test, const TNotNull<verse::mesh_component*> MeshComponent, const TCHAR* MeshAssetPath)
{
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(MeshAssetPath);
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

	// The implementation factory is keyed on the asset class: only an asset resolving to a UStaticMesh selects one.
	if (!Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
	{
		Test.AddError(FString::Printf(TEXT("Failed to resolve '%s' as a static mesh"), MeshAssetPath));
		return false;
	}
	return true;
}

/** BindStaticMesh with the engine cube. */
inline bool BindCubeMesh(FAutomationTestBase& Test, const TNotNull<verse::mesh_component*> MeshComponent)
{
	return BindStaticMesh(Test, MeshComponent, CubeMeshAssetPath);
}

/**
 * Loads the engine cube, for a test that hands the mesh to Mass without a mesh_component.
 * Returns nullptr, after reporting, when the asset does not load.
 */
inline UStaticMesh* LoadCubeMesh(FAutomationTestBase& Test)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, CubeMeshAssetPath);
	if (Mesh == nullptr)
	{
		Test.AddError(FString::Printf(TEXT("Failed to load '%s'"), CubeMeshAssetPath));
	}
	return Mesh;
}

/**
 * True when both entities sit in the same chunk of the same archetype.
 * Entities share a chunk only when their shared fragment values are the same instances.
 */
inline bool DoEntitiesShareAChunk(const FMassEntityManager& EntityManager, const FMassEntityHandle EntityA, const FMassEntityHandle EntityB)
{
	const FMassArchetypeHandle Archetype = EntityManager.GetArchetypeForEntity(EntityA);
	if (Archetype != EntityManager.GetArchetypeForEntity(EntityB))
	{
		return false;
	}
	const FMassEntityHandle Entities[] = {EntityA, EntityB};
	const FMassArchetypeEntityCollection Collection(Archetype, Entities, FMassArchetypeEntityCollection::NoDuplicates);
	const FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = Collection.GetRanges();
	return !Ranges.IsEmpty()
		&& Algo::AllOf(Ranges, [FirstChunkIndex = Ranges[0].ChunkIndex](const FMassArchetypeEntityCollection::FArchetypeEntityRange& Range) { return Range.ChunkIndex == FirstChunkIndex; });
}

/**
 * The root simulation entity of a world, creating the simulation entity actor when needed.
 * Returns nullptr, after reporting, when the world cannot provide one.
 */
inline verse::simulation_entity* ResolveRootSimulationEntity(FAutomationTestBase& Test, const TNotNull<UWorld*> World)
{
	USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
	if (!SimulationSubsystem || !SimulationSubsystem->GetOrCreateSimulationEntityActor())
	{
		Test.AddError(TEXT("The world has no simulation entity actor"));
		return nullptr;
	}
	verse::simulation_entity* Root = ASimulationEntity::GetRootSimulationEntity(World);
	if (!Root)
	{
		Test.AddError(TEXT("The world has no root simulation entity"));
	}
	return Root;
}

/**
 * Creates a child of the root carrying a transform, then detaches it.
 * A detached entity is uninitialized, so its components pick their presentation path at scene entry,
 * under the console state the test has set by then.
 */
inline verse::entity* CreateDetachedChildUnder(FAutomationTestBase& Test, const TNotNull<verse::simulation_entity*> Root)
{
	verse::entity* Child = Root->CreateEntityNative<verse::entity>();
	if (!Child || !Child->RemoveFromParentNative())
	{
		Test.AddError(TEXT("Failed to create a detached child entity"));
		return nullptr;
	}
	Child->GetOrCreateComponentByType<verse::transform_component>();
	return Child;
}

/** Scoped override of a console variable, restored on destruction. */
template <typename ValueType>
struct TScopedCVar
{
	explicit TScopedCVar(const TCHAR* InName, const ValueType Value)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		// ensureAlways rather than ensure: a plain ensure fires once per call site per process.
		// After the first failure every later test would silently run against the ambient value instead of the path it means to pin.
		ensureAlwaysMsgf(Variable != nullptr, TEXT("Console variable '%s' does not exist; the scoped override would silently no-op"), InName);
		if (Variable)
		{
			SavedValue = Get();
			Variable->Set(Value, ECVF_SetByCode);

			// Set is ignored when the variable was last set at a higher priority (command line, ini, device profile).
			ensureAlwaysMsgf(Get() == Value
				, TEXT("Console variable '%s' did not take the override; it is set at a higher priority"), InName);
		}
	}

	~TScopedCVar()
	{
		if (Variable)
		{
			// Deliberately SetByCode, not the original priority.
			// The override above already raised the variable to SetByCode, so a lower-priority restore is rejected and the test value leaks into every later test.
			// The cost is that this variable stays at SetByCode for the rest of the process.
			Variable->Set(SavedValue, ECVF_SetByCode);
		}
	}

	ValueType Get() const
	{
		if constexpr (std::is_same_v<ValueType, bool>)
		{
			return Variable->GetBool();
		}
		else
		{
			static_assert(std::is_same_v<ValueType, int32>, "TScopedCVar supports bool and int32, whose values round-trip through Set exactly");
			return Variable->GetInt();
		}
	}

	IConsoleVariable* Variable = nullptr;
	ValueType SavedValue{};
};

using FScopedBoolCVar = TScopedCVar<bool>;
using FScopedIntCVar = TScopedCVar<int32>;

/**
 * A minimal world whose SceneGraph simulation entity and Mass entity manager mirror the runtime setup, without loading a map.
 * A game world by default; the editor-world variant covers the paths that only editor worlds keep.
 * Much lighter than the Verse Scene Graph smoke test map.
 */
struct FSceneGraphGameWorldFixture
{
	/** Creates the test world and resolves the root simulation entity and the Mass entity manager; returns false (and reports an error) on failure. */
	bool Initialize(FAutomationTestBase& Test, const EWorldType::Type WorldType = EWorldType::Game)
	{
		if (!WorldWrapper.CreateTestWorld(WorldType))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}
		if (UMassSubsystemBase::DoesCoreWaitForRequest(WorldType))
		{
			// A world of this type creates its Mass core for its first content.
			// The tests on this fixture read the entity manager before they add any.
			// SceneGraphMassOnDemandCoreTest.cpp covers the creation by the first content.
			if (!UE::SceneGraphAPI::Mass::RequestMassCore(WorldWrapper.GetTestWorld()))
			{
				Test.AddError(TEXT("Failed to create the Mass core of the test world"));
				return false;
			}
		}
		// The engine's begin-frame step, which commits the nodes the world's subsystems registered (the Mass end-of-frame pass among them).
		// No engine frame passes inside an automation step, so the fixture runs it itself.
		FExecutionManager::Get().Execute(0.f);

		UWorld* World = WorldWrapper.GetTestWorld();
		RootEntity = ResolveRootSimulationEntity(Test, World);
		if (!RootEntity)
		{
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

	verse::entity* CreateDetachedChild(FAutomationTestBase& Test)
	{
		return CreateDetachedChildUnder(Test, RootEntity);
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
		if (!MeshComponent || !BindCubeMesh(Test, MeshComponent))
		{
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

	/**
	 * One world tick followed by the world's end-of-frame updates, which run the Mass end-of-frame pass.
	 * The render-state processors run from the end-of-frame pass, not from a tick group.
	 * The harness ends no engine frame, so a tick alone reaches them only as the late pass of a second unpresented tick.
	 * The fixture runs the engine's begin-frame step and the pass at their real points instead.
	 */
	void TickWorldAndSendEndOfFrameUpdates()
	{
		FExecutionManager::Get().Execute(0.01f);
		WorldWrapper.TickTestWorld();
		WorldWrapper.GetTestWorld()->SendAllEndOfFrameUpdates();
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

/**
 * Instantiates and initializes a Mass processor by class path.
 * A test can drive it deterministically through UE::Mass::Executor instead of depending on world phase ticking.
 * Resolved by path because the MassEngine processor classes are not API-exported.
 * Returns nullptr, after reporting, when the class is missing.
 * @param Outer the transient package when null, the test world for a processor that reaches its world through GetWorld
 */
inline UMassProcessor* CreateProcessorByPath(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, const TCHAR* ClassPath, UObject* Outer = nullptr)
{
	UClass* ProcessorClass = FindObject<UClass>(nullptr, ClassPath);
	if (!ProcessorClass)
	{
		Test.AddError(FString::Printf(TEXT("Processor class %s was not found"), ClassPath));
		return nullptr;
	}
	UMassProcessor* Processor = NewObject<UMassProcessor>(Outer ? Outer : GetTransientPackage(), ProcessorClass, NAME_None, RF_Transient);
	Processor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());
	return Processor;
}

/** Runs one processor over the fixture's entity manager and flushes its deferred commands. */
inline void RunProcessor(FSceneGraphGameWorldFixture& Fixture, TNotNull<UMassProcessor*> Processor)
{
	UE::Mass::FProcessingContext ProcessingContext(*Fixture.EntityManager, /*InDeltaSeconds*/0.f, /*bInFlushCommandBuffer*/true);
	UMassProcessor* Processors[] = {Processor};
	UE::Mass::Executor::RunProcessorsView(Processors, ProcessingContext);
}

/** The matrix the entity's auto-ISM slot holds, or nullptr when the entity is not linked into a group. */
inline const FMatrix* FindInstanceSlotMatrix(FSceneGraphGameWorldFixture& Fixture, TNotNull<const verse::entity*> Child)
{
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	const FMassRenderISMInstanceFragment* InstanceFragment = View.GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	const FMassRenderISMLinkFragment* LinkFragment = View.GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	if (!InstanceFragment || !LinkFragment || InstanceFragment->InstanceIndex == INDEX_NONE)
	{
		return nullptr;
	}
	const FMassRenderISMFragment& ISMFragment = FMassEntityView(*Fixture.EntityManager, LinkFragment->LinkedEntityHandle).GetFragmentData<FMassRenderISMFragment>();
	return &ISMFragment.PerInstanceSMData[InstanceFragment->InstanceIndex].Transform;
}

/** The shared game world plus the transform contributions the bridge scenarios build their entities from. */
struct FSceneGraphMassTestFixture : public FSceneGraphGameWorldFixture
{
	/**
	 * Adds the initial FTransformFragment contribution to a detached entity.
	 * Needed again after every remove-from-parent: removing uninitializes the detached entity and resets its
	 * accumulated Mass state, mirroring how components re-contribute through OnInitializedInternal on re-add.
	 */
	void AddTransformContribution(TNotNull<verse::entity*> Child)
	{
		FTransformFragment TransformFragment;
		TransformFragment.SetTransform(InitialTransform);
		UE::SceneGraphAPI::Mass::AddInitializationFragment(Child, FConstStructView::Make(TransformFragment));
	}

	/**
	 * Creates a child entity with a Mass contribution (an initial FTransformFragment), detached from the scene.
	 * CreateEntityNative parents and scene-adds the new entity immediately, so the child is removed from its parent right away,
	 * mirroring the inventory flow (RemoveFromParentNative then AddEntitiesNative), and the contribution accumulates until the caller re-adds it to the scene.
	 */
	verse::entity* CreateContributingChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = RootEntity->CreateEntityNative<verse::entity>();
		if (!Child || !Child->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}
		AddTransformContribution(Child);
		return Child;
	}

	/** Creates a contributing child and adds it to the scene outside any processing window, so its Mass entity is built synchronously. */
	verse::entity* CreateLiveChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = CreateContributingChild(Test);
		if (!Child)
		{
			return nullptr;
		}
		if (!RootEntity->AddEntitiesNative({ Child }) || !UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid())
		{
			Test.AddError(TEXT("Failed to build the Mass entity on the synchronous path"));
			return nullptr;
		}
		return Child;
	}

	const FTransform InitialTransform{FQuat::Identity, FVector(100.0, 200.0, 300.0)};
	const FTransform UpdatedTransform{FQuat::Identity, FVector(400.0, 500.0, 600.0)};
};

} // namespace SceneGraphTestFixtures

#endif // WITH_DEV_AUTOMATION_TESTS
