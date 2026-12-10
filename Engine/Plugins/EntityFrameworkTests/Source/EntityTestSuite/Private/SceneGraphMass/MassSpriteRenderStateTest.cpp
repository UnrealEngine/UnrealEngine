// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "SceneGraphTestFixtures.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "StructUtils/StructView.h"

#define UE_TEST_NAME_ROOT "System.Engine.Mass.MassEngine.Sprite"

// The editor sprite kind on the generic render-state passes, driven from a plain Mass entity with no SceneGraph component in between.
namespace MassSpriteRenderStateTests
{

using namespace SceneGraphTestFixtures;

/** The sprite render-state fragment is private to MassEngine, so the test reaches its helper by reflection, the way the generic passes view it. */
static const FMassPrimitiveRenderStateHelper* FindSpriteHelper(FMassEntityManager& EntityManager, const FMassEntityHandle Entity)
{
	const UScriptStruct* FragmentType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/MassEngine.MassEditorSpriteRenderStateFragment"));
	if (!FragmentType || !EntityManager.IsEntityValid(Entity))
	{
		return nullptr;
	}
	const FStructView Fragment = EntityManager.GetFragmentDataStruct(Entity, FragmentType);
	const FMassRenderStateFragmentBase* RenderState = Fragment.GetPtr<FMassRenderStateFragmentBase>();
	return RenderState && RenderState->HasRenderStateHelper() ? &RenderState->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>() : nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassSpriteFollowsTheRenderPoseTest, UE_TEST_NAME_ROOT ".FollowsTheRenderPose", WorldTestFlags)
bool FMassSpriteFollowsTheRenderPoseTest::RunTest(const FString& Parameters)
{
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);

	FMassEntityManager& EntityManager = *Fixture.EntityManager;

	// Textureless on purpose: the bounds and the render matrix follow the entity whether or not the icon draws.
	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(FMassEditorSpriteFragment()));

	// The offset is on the entity before its render state exists, so the setup pass is its first reader.
	FMassElementBitSet Composition;
	Composition.Add<FTransformFragment>();
	Composition.Add<FMassRenderOffsetFragment>();
	Composition.Add<FMassEditorSpriteFragment>();
	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(Composition, FMassArchetypeCreationParams{TEXT("MassSpriteRenderStateTest")});
	const FMassEntityHandle Entity = EntityManager.CreateEntity(Archetype, SharedFragmentValues);

	const FVector SimulatedLocation(0.0, 0.0, 100.0);
	const FVector SetupOffset(30.0, 0.0, 0.0);
	EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(SimulatedLocation));
	EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(Entity) = FMassRenderOffsetFragment{.Translation = SetupOffset};

	Fixture.TickWorldAndSendEndOfFrameUpdates();
	const FMassPrimitiveRenderStateHelper* Helper = FindSpriteHelper(EntityManager, Entity);
	UTEST_NOT_NULL(TEXT("The setup pass gave the sprite its render state"), Helper);
	TestTrue(TEXT("A sprite is set up with its bounds at the entity's render pose")
		, Helper->GetRenderPrimitiveFragment().WorldBounds.Origin.Equals(SimulatedLocation + SetupOffset));
	TestTrue(TEXT("A sprite renders at the entity's render pose"), Helper->GetRenderMatrix().GetOrigin().Equals(SimulatedLocation + SetupOffset));

	const FVector FadedOffset(10.0, -20.0, 0.0);
	EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(Entity).Translation = FadedOffset;
	SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, Entity);
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Helper = FindSpriteHelper(EntityManager, Entity);
	UTEST_NOT_NULL(TEXT("The sprite keeps its render state through an offset change"), Helper);
	TestTrue(TEXT("A render offset change moves the sprite's bounds")
		, Helper->GetRenderPrimitiveFragment().WorldBounds.Origin.Equals(SimulatedLocation + FadedOffset));

	EntityManager.RemoveFragmentFromEntity(Entity, FMassRenderOffsetFragment::StaticStruct());
	SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, Entity);
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Helper = FindSpriteHelper(EntityManager, Entity);
	UTEST_NOT_NULL(TEXT("The sprite keeps its render state once the offset is gone"), Helper);
	TestTrue(TEXT("A sprite whose entity loses its offset returns to the simulated pose")
		, Helper->GetRenderPrimitiveFragment().WorldBounds.Origin.Equals(SimulatedLocation));

	EntityManager.DestroyEntity(Entity);
	return true;
}

} // namespace MassSpriteRenderStateTests

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
