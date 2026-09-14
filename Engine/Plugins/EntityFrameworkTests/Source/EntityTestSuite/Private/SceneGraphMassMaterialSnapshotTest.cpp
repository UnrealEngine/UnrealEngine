// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MassEntitySubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

#define MATERIAL_SNAPSHOT_TEST_ROOT "System.Engine.SceneGraph.Mass.MaterialSnapshot"

// Coverage for the material override snapshot's contract with verse::material wrappers.
// The snapshot is taken once per materials change and never refreshed: a wrapper whose asset path is still unassigned
// snapshots as an unassigned slot (the override fragment is suppressed, as for untouched Verse field defaults), and a
// wrapper whose path changes underneath the snapshot reports the unsupported ordering instead of propagating it.
namespace SceneGraphMassMaterialSnapshotTests
{

// Tests that create a UWorld must not be smoke tests: smoke tests can execute during engine pre-init,
// before UWorld::CreateWorld is safe to call.
constexpr EAutomationTestFlags MaterialSnapshotTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Prebuilt engine asset, resolving to a real UStaticMesh so a mesh_component picks the static mesh implementation. */
static const TCHAR* SnapshotMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");

/** Prebuilt engine material the resolved wrappers point at; loaded up front so resolution never sync-loads mid-test. */
static const TCHAR* SnapshotMaterialAssetPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

/** A second prebuilt engine material, so a wrapper can be re-pointed under a snapshot; never resolved, so it needs no preload. */
static const TCHAR* SecondSnapshotMaterialAssetPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");

/** Scoped override of a boolean console variable, restored on destruction. */
struct FScopedBoolCVarForSnapshotTests
{
	explicit FScopedBoolCVarForSnapshotTests(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		// ensureAlways rather than ensure: these fire once per call site per process otherwise,
		// so after the first failure every later test would silently run against the ambient value instead of the path it means to pin.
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

	~FScopedBoolCVarForSnapshotTests()
	{
		if (Variable)
		{
			// Deliberately SetByCode, not the original priority:
			// the override above already raised the variable to SetByCode, so a lower-priority restore is rejected and
			// the test value leaks into every later test.
			// The cost is that this variable stays at SetByCode for the rest of the process.
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bSavedValue = false;
};

/**
 * Minimal duplicate of the SceneGraphMassTest fixture: a game world whose SceneGraph simulation entity and Mass
 * entity manager mirror the runtime setup. Duplicated rather than shared because the suites live in sibling
 * translation units whose namespaces must not collide under unity builds.
 */
struct FMaterialSnapshotTestFixture
{
	/** Creates the test world and resolves the root simulation entity and Mass entity manager; returns false (and reports an error) on failure. */
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::Game))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}

		UWorld* World = WorldWrapper.GetTestWorld();

		USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
		ASimulationEntity* SimulationEntityActor = SimulationSubsystem ? SimulationSubsystem->GetOrCreateSimulationEntityActor() : nullptr;
		if (!SimulationEntityActor)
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

		if (!World->GetSubsystem<UMassEntitySubsystem>())
		{
			Test.AddError(TEXT("The test world has no Mass entity subsystem"));
			return false;
		}
		return true;
	}

	/**
	 * Creates a detached child carrying a transform component and a mesh_component bound to the engine cube,
	 * then adds it to the scene so its Mass entity builds synchronously.
	 * Returns nullptr, after reporting, when the child, the component, or the mesh asset could not be set up.
	 */
	verse::mesh_component* CreateLiveMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		OutChild = RootEntity->CreateEntityNative<verse::entity>();
		if (!OutChild || !OutChild->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}

		// The mesh implementation creates a transform component when the entity has none; add it up front, as the
		// runtime flow does.
		OutChild->GetOrCreateComponentByType<verse::transform_component>();

		verse::mesh_component* MeshComponent = OutChild->GetOrCreateComponentByType<verse::mesh_component>();
		if (!MeshComponent)
		{
			Test.AddError(TEXT("Failed to add a mesh component to the detached child"));
			return nullptr;
		}

		verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(SnapshotMeshAssetPath);
		MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

		// The implementation factory is keyed on the asset class: only an asset resolving to a UStaticMesh selects one.
		if (!Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
		{
			Test.AddError(FString::Printf(TEXT("Failed to resolve '%s' as a static mesh"), SnapshotMeshAssetPath));
			return nullptr;
		}

		if (!RootEntity->AddEntitiesNative({ OutChild }) || !UE::SceneGraphAPI::Mass::GetEntityView(OutChild).IsValid())
		{
			Test.AddError(TEXT("Failed to build the Mass entity on the synchronous path"));
			return nullptr;
		}
		return MeshComponent;
	}

	// Mass representation for SceneGraph entities is target-dependent; force it on for the test duration.
	FScopedBoolCVarForSnapshotTests EnableMassEntities{TEXT("SceneGraph.CreateMassEntity"), true};

	// FTestWorldWrapper destroys the world context before the world, so the simulation entity actor teardown would log
	// "UWorld::DestroyActor: World has no context".
	// Skipping it is safe here: each test world lives in a uniquely named transient package,
	// so the deterministic actor name cannot clash before the world is garbage collected.
	FScopedBoolCVarForSnapshotTests SkipSimulationActorDestroyOnCleanup{TEXT("SceneGraph.DestroySimulationEntityActorOnWorldCleanup"), false};
	FTestWorldWrapper WorldWrapper;
	verse::simulation_entity* RootEntity = nullptr;
};

/** Wrapper with no asset path assigned yet, standing in for a fresh digest instance whose lazy resolution has not run. */
static verse::material* CreateUnresolvedWrapper()
{
	return NewObject<verse::material>(GetTransientPackage(), NAME_None, RF_Transient);
}

// The snapshot never refreshes, so an unresolved wrapper must not leave a stale override behind: unresolved at snapshot
// time it is an unassigned slot, and the override fragment is suppressed like any untouched Verse field default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialUnresolvedSnapshotTest,
	MATERIAL_SNAPSHOT_TEST_ROOT ".UnresolvedWrapperContributesNoOverride", MaterialSnapshotTestFlags)
bool FSceneGraphMassMaterialUnresolvedSnapshotTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVarForSnapshotTests EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVarForSnapshotTests EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	MeshComponent->SetMaterial(CreateUnresolvedWrapper(), 0);

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), View.IsValid());
	UTEST_NULL(TEXT("An unresolved wrapper leaves no override fragment"), View.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());
	return true;
}

// A wrapper's asset path is final once a consumer holds its snapshot: a later change is reported, and the snapshot
// deliberately stays as taken rather than following the new path.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialPathChangeReportedTest,
	MATERIAL_SNAPSHOT_TEST_ROOT ".PathChangeUnderSnapshotIsReported", MaterialSnapshotTestFlags)
bool FSceneGraphMassMaterialPathChangeReportedTest::RunTest(const FString& Parameters)
{
	// UVerseAssetPtr::SetAssetPath reports the one path change below through an ensureAlways
	// (so a rerun in the same process reports it again).
	// The report logs one error per line - the condition, the message (twice), "=== Handled ensure: ===", "Stack:", the callstack and blank
	// separators - so the log side is only silenced, and the positive check goes through the ensure delegate instead.
	AddExpectedErrorPlain(TEXT("hold a snapshot of the previous resolution"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);

	int32 ReportedPathChanges = 0;
	const FDelegateHandle EnsureHandle = FCoreDelegates::OnEnsureFailed.AddLambda(
		[&ReportedPathChanges](const ANSICHAR*, const ANSICHAR*, int32, const TCHAR* Msg, const TCHAR*)
		{
			if (FCString::Strstr(Msg, TEXT("hold a snapshot of the previous resolution")))
			{
				++ReportedPathChanges;
			}
		});
	ON_SCOPE_EXIT
	{
		FCoreDelegates::OnEnsureFailed.Remove(EnsureHandle);
	};

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVarForSnapshotTests EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVarForSnapshotTests EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UMaterialInterface* SnapshottedMaterial = LoadObject<UMaterialInterface>(nullptr, SnapshotMaterialAssetPath);
	UTEST_NOT_NULL(TEXT("The engine material the wrapper points at loads"), SnapshottedMaterial);

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	verse::material* Wrapper = CreateUnresolvedWrapper();
	Wrapper->SetAssetPath(SnapshotMaterialAssetPath);
	MeshComponent->SetMaterial(Wrapper, 0);

	const FMassOverrideMaterialsFragment* Overrides = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("The resolved wrapper snapshots into an override fragment"), Overrides);
	UTEST_EQUAL(TEXT("The override slot carries the snapshotted material"), Overrides->OverrideMaterials[0].Get(), SnapshottedMaterial);

	UTEST_EQUAL(TEXT("Nothing is reported while the path stands"), ReportedPathChanges, 0);

	// A second real material rather than unassigning: in the editor UpdateSoftObjectPtr backfills an empty path from the
	// editor asset, which would undo the change.
	{
#if !UE_BUILD_SHIPPING
		// The path change is meant to ensure; keep an attached debugger from breaking on it.
		const TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
		Wrapper->SetAssetPath(SecondSnapshotMaterialAssetPath);
	}
	UTEST_EQUAL(TEXT("The path change under the snapshot is reported exactly once"), ReportedPathChanges, 1);

	Overrides = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("The snapshot is not refreshed by the path change"), Overrides);
	UTEST_EQUAL(TEXT("The override slot still carries the snapshotted material"), Overrides->OverrideMaterials[0].Get(), SnapshottedMaterial);
	return true;
}

} // SceneGraphMassMaterialSnapshotTests

#undef MATERIAL_SNAPSHOT_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
