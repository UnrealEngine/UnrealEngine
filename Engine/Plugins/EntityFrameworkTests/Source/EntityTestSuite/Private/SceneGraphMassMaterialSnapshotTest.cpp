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
#include "SceneGraphTestFixtures.h"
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

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::WorldTestFlags;

/** Prebuilt engine material the resolved wrappers point at; loaded up front so resolution never sync-loads mid-test. */
static const TCHAR* SnapshotMaterialAssetPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

/** A second prebuilt engine material, so a wrapper can be re-pointed under a snapshot; never resolved, so it needs no preload. */
static const TCHAR* SecondSnapshotMaterialAssetPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");


/** The shared game world plus a live cube mesh child, the subject of every snapshot scenario. */
struct FMaterialSnapshotTestFixture : public SceneGraphTestFixtures::FSceneGraphGameWorldFixture
{
	/**
	 * CreateDetachedMeshChild, then adds it to the scene so its Mass entity builds synchronously.
	 * Returns nullptr, after reporting, when the child could not be set up or built.
	 */
	verse::mesh_component* CreateLiveMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		verse::mesh_component* MeshComponent = CreateDetachedMeshChild(Test, OutChild);
		if (!MeshComponent)
		{
			return nullptr;
		}
		if (!RootEntity->AddEntitiesNative({ OutChild }) || !UE::SceneGraphAPI::Mass::GetEntityView(OutChild).IsValid())
		{
			Test.AddError(TEXT("Failed to build the Mass entity on the synchronous path"));
			return nullptr;
		}
		return MeshComponent;
	}
};

/** Wrapper with no asset path assigned yet, standing in for a fresh digest instance whose lazy resolution has not run. */
static verse::material* CreateUnresolvedWrapper()
{
	return NewObject<verse::material>(GetTransientPackage(), NAME_None, RF_Transient);
}

// The snapshot never refreshes, so an unresolved wrapper must not leave a stale override behind: unresolved at snapshot
// time it is an unassigned slot, and the override fragment is suppressed like any untouched Verse field default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialUnresolvedSnapshotTest,
	MATERIAL_SNAPSHOT_TEST_ROOT ".UnresolvedWrapperContributesNoOverride", WorldTestFlags)
bool FSceneGraphMassMaterialUnresolvedSnapshotTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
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
	MATERIAL_SNAPSHOT_TEST_ROOT ".PathChangeUnderSnapshotIsReported", WorldTestFlags)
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
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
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
