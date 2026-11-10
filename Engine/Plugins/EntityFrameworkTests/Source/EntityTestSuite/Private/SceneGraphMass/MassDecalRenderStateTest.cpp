// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Decal/MassDecalRenderStateHelper.h"
#include "Decal/MassEngineDecalFragments.h"
#include "DeferredDecalSceneProxyDesc.h"
#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassRenderStateHelper.h"
#include "SceneGraphTestFixtures.h"
#include "SceneInterface.h"
#include "SceneProxies/DeferredDecalProxy.h"
#include "StructUtils/StructView.h"

#define UE_TEST_NAME_ROOT "System.Engine.Mass.MassEngine.Decal"

// The decal kind on the generic render-state passes, driven from a plain Mass entity with no SceneGraph component in between.
// RenderStateLifecycle covers what holds in every world, RenderStateProxy what needs a render scene.
namespace MassDecalRenderStateTests
{

using namespace SceneGraphTestFixtures;

// Pinned so a new desc or batch field fails this file's compilation until FMassDecalRenderStateHelper accounts for it.
#if PLATFORM_WINDOWS
static_assert(sizeof(FDeferredDecalSceneProxyDesc) == 224, "FDeferredDecalSceneProxyDesc changed; update FMassDecalRenderStateHelper");
static_assert(sizeof(FDeferredDecalUpdateParams) == 208, "FDeferredDecalUpdateParams changed; update FMassDecalRenderStateHelper");
#endif // PLATFORM_WINDOWS

/** The decal render-state fragment is private to MassEngine, so the test reaches its helper by reflection, the way the generic passes view it. */
static const FMassDecalRenderStateHelper* FindDecalHelper(FMassEntityManager& EntityManager, const FMassEntityHandle Entity)
{
	const UScriptStruct* FragmentType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/MassEngine.MassDecalRenderStateFragment"));
	if (!FragmentType || !EntityManager.IsEntityValid(Entity))
	{
		return nullptr;
	}
	const FStructView Fragment = EntityManager.GetFragmentDataStruct(Entity, FragmentType);
	const FMassRenderStateFragmentBase* RenderState = Fragment.GetPtr<FMassRenderStateFragmentBase>();
	return RenderState && RenderState->HasRenderStateHelper() ? &RenderState->GetRenderStateHelper<FMassDecalRenderStateHelper>() : nullptr;
}

/** One plain Mass decal entity in a playing test world, with the observables both tests read. */
struct FDecalTestScene
{
	FSceneGraphGameWorldFixture Fixture;
	UMassSignalSubsystem* SignalSubsystem = nullptr;
	FMassEntityHandle Entity;

	bool Initialize(FAutomationTestBase& Test)
	{
		if (!Fixture.Initialize(Test))
		{
			return false;
		}
		if (!Test.TestTrue(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld()))
		{
			return false;
		}
		SignalSubsystem = GetWorld()->GetSubsystem<UMassSignalSubsystem>();
		if (!Test.TestNotNull(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem))
		{
			return false;
		}

		FMassEntityManager& EntityManager = GetEntityManager();

		// Null material on purpose: the desc build falls back to the engine default decal material.
		FMassDecalFragment DecalFragment;
		constexpr double DecalExtent = 64.0;
		DecalFragment.DecalSize = FVector(DecalExtent);
		FMassArchetypeSharedFragmentValues SharedFragmentValues;
		SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(DecalFragment));

		// The composition declares the const shared fragment, so CreateEntity does not derive a second archetype from the shared values.
		FMassElementBitSet Composition;
		Composition.Add<FTransformFragment>();
		Composition.Add<FMassDecalInstanceFragment>();
		Composition.Add<FMassDecalFragment>();
		const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(Composition, FMassArchetypeCreationParams{TEXT("MassDecalRenderStateTest")});
		Entity = EntityManager.CreateEntity(Archetype, SharedFragmentValues);
		SetLocation(FVector(0.0, 0.0, 100.0));
		return true;
	}

	UWorld* GetWorld() const
	{
		return Fixture.WorldWrapper.GetTestWorld();
	}

	FMassEntityManager& GetEntityManager() const
	{
		return *Fixture.EntityManager;
	}

	FMassDecalInstanceFragment& GetInstanceFragment() const
	{
		return GetEntityManager().GetFragmentDataChecked<FMassDecalInstanceFragment>(Entity);
	}

	/** Pitched to project onto the ground, as ADecalActor is. */
	void SetLocation(const FVector& Location) const
	{
		GetEntityManager().GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(FRotator(-90.0, 0.0, 0.0), Location));
	}

	void Signal(const FName SignalName) const
	{
		SignalSubsystem->SignalEntity(SignalName, Entity);
	}

	/** The created tag is the observable for the pass ordering. */
	bool TickAndHasCreatedTag()
	{
		Fixture.TickWorldAndSendEndOfFrameUpdates();
		FMassEntityManager& EntityManager = GetEntityManager();
		return EntityManager.IsEntityValid(Entity) && FMassEntityView(EntityManager, Entity).HasTag<FMassDecalSceneProxyCreatedTag>();
	}

	const FMassDecalRenderStateHelper* FindHelper() const
	{
		return FindDecalHelper(GetEntityManager(), Entity);
	}

	const FDeferredDecalProxy* GetProxy() const
	{
		const FMassDecalRenderStateHelper* Helper = FindHelper();
		return Helper ? Helper->GetDecalSceneProxy() : nullptr;
	}
};

// The pass flow that holds with or without a render scene: setup, the created tag across every signal, and the strip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDecalRenderStateLifecycleTest, UE_TEST_NAME_ROOT ".RenderStateLifecycle", WorldTestFlags)
bool FMassDecalRenderStateLifecycleTest::RunTest(const FString& Parameters)
{
	FDecalTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	// One end-of-frame pass runs both stages: Setup adds the render-state fragment, then Apply runs the create pass and adds the tag.
	UTEST_TRUE(TEXT("The decal's create pass ran"), Scene.TickAndHasCreatedTag());
	UTEST_NOT_NULL(TEXT("The setup pass gave the decal its render state"), Scene.FindHelper());

	Scene.GetInstanceFragment().DecalColor = FLinearColor::Red;
	Scene.Signal(UE::Mass::Signals::DecalVisualPropertyChanged);
	TestTrue(TEXT("A color change keeps the created tag"), Scene.TickAndHasCreatedTag());

	Scene.SetLocation(FVector(250.0, -50.0, 100.0));
	Scene.Signal(UE::Mass::Signals::TransformChanged);
	TestTrue(TEXT("A move keeps the created tag"), Scene.TickAndHasCreatedTag());

	Scene.Signal(UE::Mass::Signals::RenderStateDirty);
	TestTrue(TEXT("The primitive rebuild sweep never reaches a decal"), Scene.TickAndHasCreatedTag());

	Scene.GetEntityManager().RemoveFragmentFromEntity(Scene.Entity, FMassDecalInstanceFragment::StaticStruct());
	TestFalse(TEXT("Removing an authored fragment strips the created tag"), Scene.TickAndHasCreatedTag());
	TestNull(TEXT("Removing an authored fragment strips the render state"), Scene.FindHelper());

	Scene.GetEntityManager().DestroyEntity(Scene.Entity);
	return true;
}

// What the live proxy is given: the desc is the observable, and the proxy pointer for a rebuild.
// Needs a render scene, so it does not run under a null RHI.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDecalRenderStateProxyTest, UE_TEST_NAME_ROOT ".RenderStateProxy", WorldTestFlags | EAutomationTestFlags::NonNullRHI)
bool FMassDecalRenderStateProxyTest::RunTest(const FString& Parameters)
{
	FDecalTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}
	const UWorld* World = Scene.GetWorld();
	UTEST_TRUE(TEXT("The test world has a render scene"), World->Scene && World->Scene->GetRenderScene());

	UTEST_TRUE(TEXT("The decal's create pass ran"), Scene.TickAndHasCreatedTag());
	const FDeferredDecalProxy* CreatedProxy = Scene.GetProxy();
	UTEST_NOT_NULL(TEXT("The create pass gave the decal a proxy"), CreatedProxy);
	const FMassDecalRenderStateHelper* Helper = Scene.FindHelper();
	UTEST_NOT_NULL(TEXT("The decal has its render state"), Helper);

	Scene.GetInstanceFragment().DecalColor = FLinearColor::Red;
	Scene.Signal(UE::Mass::Signals::DecalVisualPropertyChanged);
	TestTrue(TEXT("A color change keeps the created tag"), Scene.TickAndHasCreatedTag());
	TestTrue(TEXT("A color change keeps the proxy pointer"), Scene.GetProxy() == CreatedProxy);
	TestEqual(TEXT("The desc follows the in-place update"), Helper->GetDecalSceneProxyDesc().DecalColor, FLinearColor::Red);

	// A color written without its signal: a move must not pick it up.
	Scene.GetInstanceFragment().DecalColor = FLinearColor::Green;
	const FVector MovedLocation(250.0, -50.0, 100.0);
	Scene.SetLocation(MovedLocation);
	Scene.Signal(UE::Mass::Signals::TransformChanged);
	TestTrue(TEXT("A move keeps the created tag"), Scene.TickAndHasCreatedTag());
	TestTrue(TEXT("A move keeps the proxy pointer"), Scene.GetProxy() == CreatedProxy);
	TestTrue(TEXT("The desc follows the move"), Helper->GetDecalSceneProxyDesc().TransformWithDecalScale.GetLocation().Equals(MovedLocation));
	TestEqual(TEXT("A move leaves the color the proxy was given"), Helper->GetDecalSceneProxyDesc().DecalColor, FLinearColor::Red);

	Scene.Signal(UE::Mass::Signals::RenderStateDirty);
	TestTrue(TEXT("The primitive rebuild sweep never reaches a decal"), Scene.TickAndHasCreatedTag());
	TestTrue(TEXT("The primitive rebuild sweep keeps the proxy pointer"), Scene.GetProxy() == CreatedProxy);

	// The spawn time only matters to an armed fade, and this decal keeps the default zero fade durations, so a re-stamp must not rebuild it.
	const float OriginalSpawnTimeSeconds = Helper->GetDecalSceneProxyDesc().InitializationWorldTimeSeconds;
	Scene.GetInstanceFragment().SpawnTimeSeconds = OriginalSpawnTimeSeconds + 5.f;
	Scene.Signal(UE::Mass::Signals::DecalVisualPropertyChanged);
	TestTrue(TEXT("A spawn-time change on a decal without fades keeps the created tag"), Scene.TickAndHasCreatedTag());
	const float UpdatedSpawnTimeSeconds = Helper->GetDecalSceneProxyDesc().InitializationWorldTimeSeconds;
	TestEqual(TEXT("An in-place update leaves the desc's spawn time alone"), UpdatedSpawnTimeSeconds, OriginalSpawnTimeSeconds);

	Scene.Signal(UE::Mass::Signals::DecalRenderStateInvalidated);
	TestFalse(TEXT("An invalidation rebuilds the proxy"), Scene.TickAndHasCreatedTag());
	TestTrue(TEXT("The rebuilt proxy is created on the following tick"), Scene.TickAndHasCreatedTag());
	const FDeferredDecalProxy* RebuiltProxy = Scene.GetProxy();
	UTEST_NOT_NULL(TEXT("The rebuilt decal has a proxy"), RebuiltProxy);

	Scene.GetEntityManager().RemoveFragmentFromEntity(Scene.Entity, FTransformFragment::StaticStruct());
	Scene.Signal(UE::Mass::Signals::DecalVisualPropertyChanged);
	TestTrue(TEXT("A decal that loses its transform keeps the created tag"), Scene.TickAndHasCreatedTag());
	TestTrue(TEXT("A decal that loses its transform keeps its proxy"), Scene.GetProxy() == RebuiltProxy);

	Scene.GetEntityManager().RemoveFragmentFromEntity(Scene.Entity, FMassDecalInstanceFragment::StaticStruct());
	TestFalse(TEXT("Removing an authored fragment strips the created tag"), Scene.TickAndHasCreatedTag());
	TestNull(TEXT("Removing an authored fragment strips the render state"), Scene.FindHelper());

	Scene.GetEntityManager().DestroyEntity(Scene.Entity);
	return true;
}

} // namespace MassDecalRenderStateTests

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
