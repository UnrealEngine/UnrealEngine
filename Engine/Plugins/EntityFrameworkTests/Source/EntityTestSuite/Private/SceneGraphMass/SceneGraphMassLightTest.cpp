// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/LightComponent.h"
#include "DirectionalLightEntityComponent.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Light/MassEngineLightFragments.h"
#include "LightEntityComponent.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/App.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "TransformEntityComponent.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Lights"

/**
 * Entity-level coverage of the Mass light presentation.
 * A local light entering the scene carries MassEngine's light fragments and keeps them in step with its Verse setters.
 * Directional lights and the disabled console variable stay on the proxy-actor path.
 * An editor world takes the Mass path as well, where the light also publishes the editor sprite a viewport click hits.
 */
namespace SceneGraphMassLightTests
{

using namespace SceneGraphTestFixtures;

/** Expects the actor path for one light class under one console value: no light fragment, a proxy light component. */
template <typename TLightComponent>
bool ExpectActorPath(FAutomationTestBase& Test, const bool bMassLightsEnabled)
{
	FScopedBoolCVar MassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, bMassLightsEnabled};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	TLightComponent* Light = Fixture.CreateDetachedChildWith<TLightComponent>(Test, Child);
	if (!Light)
	{
		return false;
	}

	if (!Test.TestTrue(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child })))
	{
		return false;
	}
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	if (!Test.TestTrue(TEXT("The entity has a Mass representation"), View.IsValid()))
	{
		return false;
	}

	Test.TestNull(TEXT("No light fragment is contributed"), View.GetFragmentDataPtr<FMassLightFragment>());
	Test.TestNotNull(TEXT("The proxy light component exists"), Light->GetProxyLightComponent());

	// Removed while the world still has its context, so the proxy actor is not left to the world wrapper's teardown.
	return Test.TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

/**
 * Counts the light signals raised for one Mass entity while in scope.
 * The created tag only shows a rebuild where the process can render, so the setter tests also check the signal a setter raises.
 */
struct FScopedLightSignalCounter
{
	FScopedLightSignalCounter(UMassSignalSubsystem& InSignalSubsystem, const FMassEntityHandle InEntity)
		: SignalSubsystem(InSignalSubsystem)
		, InvalidatedHandle(Subscribe(UE::Mass::Signals::LightRenderStateInvalidated, InEntity, NumInvalidated))
		, DynamicPropertyChangedHandle(Subscribe(UE::Mass::Signals::LightDynamicPropertyChanged, InEntity, NumDynamicPropertyChanged))
	{
	}

	~FScopedLightSignalCounter()
	{
		SignalSubsystem.GetSignalDelegateByName(UE::Mass::Signals::LightRenderStateInvalidated).Remove(InvalidatedHandle);
		SignalSubsystem.GetSignalDelegateByName(UE::Mass::Signals::LightDynamicPropertyChanged).Remove(DynamicPropertyChangedHandle);
	}

	UE_NONCOPYABLE(FScopedLightSignalCounter);

	int32 NumInvalidated = 0;
	int32 NumDynamicPropertyChanged = 0;

private:
	FDelegateHandle Subscribe(const FName SignalName, const FMassEntityHandle Entity, int32& OutCount)
	{
		return SignalSubsystem.GetSignalDelegateByName(SignalName).AddLambda(
			[Entity, &OutCount](FName, const TConstArrayView<FMassEntityHandle> Entities)
			{
				OutCount += Entities.Contains(Entity) ? 1 : 0;
			});
	}

	UMassSignalSubsystem& SignalSubsystem;
	FDelegateHandle InvalidatedHandle;
	FDelegateHandle DynamicPropertyChangedHandle;
};

} // namespace SceneGraphMassLightTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightEntityCarriesFragmentsTest, UE_TEST_NAME_ROOT ".EntityCarriesLightFragments", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightEntityCarriesFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	Light->SetIntensity(Eaccessor{}, 777.0);
	Light->SetAttenuationRadius(Eaccessor{}, TOptional<double>(1234.0));

	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());

		const FMassLightFragment* LightFragment = View.GetFragmentDataPtr<FMassLightFragment>();
		const FMassLightRadianceFragment* RadianceFragment = View.GetFragmentDataPtr<FMassLightRadianceFragment>();
		const FMassLightInfluenceFragment* InfluenceFragment = View.GetFragmentDataPtr<FMassLightInfluenceFragment>();
		UTEST_NOT_NULL(TEXT("Light fragment"), LightFragment);
		UTEST_NOT_NULL(TEXT("Radiance fragment"), RadianceFragment);
		UTEST_NOT_NULL(TEXT("Influence fragment"), InfluenceFragment);

		TestTrue(TEXT("A sphere light presents as a point light"), LightFragment->LightType == EMassLightType::Point);
		TestTrue(TEXT("An enabled light affects the world"), LightFragment->bAffectsWorld != 0);
		TestEqual(TEXT("Intensity reached the radiance fragment"), RadianceFragment->Intensity, 777.0f);
		TestEqual(TEXT("Attenuation radius reached the influence fragment"), InfluenceFragment->AttenuationRadius, 1234.0f);
		TestNull(TEXT("The Mass path spawns no proxy light component"), Light->GetProxyLightComponent());
	}

	// Outside a Mass processing window the setters write the live fragments synchronously.
	// The view is fetched again because a write may move the entity.
	Light->Disable();
	Light->SetIntensity(Eaccessor{}, 42.0);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the writes"), View.IsValid());
		TestFalse(TEXT("Disable clears bAffectsWorld"), View.GetFragmentDataPtr<FMassLightFragment>()->bAffectsWorld != 0);
		TestEqual(TEXT("A later intensity write lands"), View.GetFragmentDataPtr<FMassLightRadianceFragment>()->Intensity, 42.0f);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	TestFalse(TEXT("The Mass entity goes away with the scene removal"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightPendingWriteWinsTest, UE_TEST_NAME_ROOT ".PendingWriteKeepsLatestValue", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightPendingWriteWinsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	// The pending path only exists while creation is batched, so the default is pinned rather than assumed.
	FScopedBoolCVar BatchCreation{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	Light->SetIntensity(Eaccessor{}, 777.0);

	// A Verse OnAddedToScene handler setting a value runs inside the creation batch,
	// after the light already published its fragments into the pending composition.
	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch CreationBatch;
		UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_FALSE(TEXT("Inside the batch the Mass entity is still pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
		Light->SetIntensity(Eaccessor{}, 42.0);
	}

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The batch built the Mass entity"), View.IsValid());
	const FMassLightRadianceFragment* RadianceFragment = View.GetFragmentDataPtr<FMassLightRadianceFragment>();
	UTEST_NOT_NULL(TEXT("Radiance fragment"), RadianceFragment);
	TestEqual(TEXT("The write made while pending is the one that landed"), RadianceFragment->Intensity, 42.0f);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightRadianceUpdatesInPlaceTest, UE_TEST_NAME_ROOT ".RadianceChangeUpdatesProxyInPlace"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightRadianceUpdatesInPlaceTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	Light->SetIntensity(Eaccessor{}, 777.0);
	Light->SetAttenuationRadius(Eaccessor{}, TOptional<double>(1234.0));
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// The created tag is the observable where the process can render: a rebuild drops it for one tick, an in-place update never touches it.
	const auto TickAndHasProxyTag = [&Fixture, Child](const int32 TickCount)
	{
		for (int32 Index = 0; Index < TickCount; ++Index)
		{
			Fixture.TickWorldAndSendEndOfFrameUpdates();
		}
		return UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>();
	};
	// Two frames cover the entity's deferred creation and the pass that adds the render-state fragment, the proxy and the tag.
	UTEST_TRUE(TEXT("The light carries the created tag"), TickAndHasProxyTag(2));

	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	SceneGraphMassLightTests::FScopedLightSignalCounter Signals(*SignalSubsystem, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetEntity());

	Light->SetIntensity(Eaccessor{}, 42.0);
	TestTrue(TEXT("An intensity change keeps the created tag"), TickAndHasProxyTag(1));
	TestEqual(TEXT("An intensity change raises the dynamic property signal"), Signals.NumDynamicPropertyChanged, 1);
	TestEqual(TEXT("An intensity change does not invalidate the render state"), Signals.NumInvalidated, 0);

	// A process that cannot render creates no render state and keeps the light's gate closed.
	// A rebuild there has nothing to destroy or create, so it is dropped and reads like the in-place case above.
	const bool bCanRender = FApp::CanEverRender();

	Light->SetSourceRadius(Eaccessor{}, 25.0);
	TestTrue(TEXT("A source radius change rebuilds the proxy where the process can render"), TickAndHasProxyTag(1) == !bCanRender);
	TestEqual(TEXT("A source radius change invalidates the render state"), Signals.NumInvalidated, 1);
	TestTrue(TEXT("The light carries the created tag after the following tick"), TickAndHasProxyTag(1));

	Light->SetSpecularScale(Eaccessor{}, 0.5);
	TestTrue(TEXT("A specular scale change is radiance-only but the proxy only takes it at construction, so it rebuilds where the process can render")
		, TickAndHasProxyTag(1) == !bCanRender);
	TestEqual(TEXT("A specular scale change raises the dynamic property signal"), Signals.NumDynamicPropertyChanged, 2);
	TestTrue(TEXT("The light carries the created tag after the following tick"), TickAndHasProxyTag(1));

	Light->Disable();
	TestTrue(TEXT("Disabling the light rebuilds where the process can render"), TickAndHasProxyTag(1) == !bCanRender);
	TestEqual(TEXT("Disabling the light invalidates the render state"), Signals.NumInvalidated, 2);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightAssetsChangeSwapsSharedFragmentTest, UE_TEST_NAME_ROOT ".AssetsChangeSwapsSharedFragment"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightAssetsChangeSwapsSharedFragmentTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const auto TickAndHasProxyTag = [&Fixture, Child](const int32 TickCount)
	{
		for (int32 Index = 0; Index < TickCount; ++Index)
		{
			Fixture.TickWorldAndSendEndOfFrameUpdates();
		}
		return UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>();
	};
	UTEST_TRUE(TEXT("The light carries the created tag"), TickAndHasProxyTag(2));

	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	SceneGraphMassLightTests::FScopedLightSignalCounter Signals(*SignalSubsystem, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetEntity());

	const FMassLightAssetsFragment* AssetsBefore = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>();
	UTEST_NOT_NULL(TEXT("The entity carries the const shared assets fragment"), AssetsBefore);
	TestNull(TEXT("No IES profile before the setter"), AssetsBefore->IESTexture.Get());

	// A transient profile resolves by path like a loaded asset, which is all the Verse texture wrapper needs.
	UTextureLightProfile* Profile = NewObject<UTextureLightProfile>(GetTransientPackage(), NAME_None, RF_Transient);
	Light->SetIESProfileTextureFromProfileTexture(Profile);
	// A process that cannot render holds no render state behind a closed gate, so there the rebuild is dropped and the tag stays.
	TestTrue(TEXT("An asset change rebuilds the proxy where the process can render"), TickAndHasProxyTag(1) == !FApp::CanEverRender());
	TestEqual(TEXT("An asset change invalidates the render state"), Signals.NumInvalidated, 1);
	const FMassLightAssetsFragment* AssetsAfter = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>();
	UTEST_NOT_NULL(TEXT("The entity still carries an assets fragment"), AssetsAfter);
	TestEqual(TEXT("The shared fragment was swapped for one holding the profile"), AssetsAfter->IESTexture.Get(), Profile);
	TestTrue(TEXT("The light carries the created tag after the following tick"), TickAndHasProxyTag(1));

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}
#endif // WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightComponentRemovalStripsFragmentsTest, UE_TEST_NAME_ROOT ".ComponentRemovalStripsFragments"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightComponentRemovalStripsFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The light carries the created tag"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>());

	// The entity stays in the scene: this is the path where the component's own removal must strip what it published.
	UTEST_TRUE(TEXT("Removing the light component succeeds"), Child->RemoveComponent(Light));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity keeps its Mass representation"), View.IsValid());
	TestNull(TEXT("The light fragment is gone"), View.GetFragmentDataPtr<FMassLightFragment>());
	TestNull(TEXT("The radiance fragment is gone"), View.GetFragmentDataPtr<FMassLightRadianceFragment>());
	TestNull(TEXT("The influence fragment is gone"), View.GetFragmentDataPtr<FMassLightInfluenceFragment>());
	TestNull(TEXT("The const shared assets fragment is gone"), View.GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>());
	// The destroy observers strip the render state and defer the created tag removal to the next flush.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	TestFalse(TEXT("The created tag is gone with the render state"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>());

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

#if WITH_EDITOR
namespace SceneGraphMassLightTests
{

/**
 * Whether a light entity in an editor world carries the Mass editor sprite.
 * It does not while the editor draws its own light icon, which Editor.EnableITFVisualizer turns on by default.
 * Both console variables involved are read only, so a test cannot choose a side.
 */
static bool EditorWorldLightPublishesSprite()
{
	return !UE::SceneGraphLights::UsesEditorLightIcon(ESceneGraphLightType::Sphere);
}

} // namespace SceneGraphMassLightTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightEditorWorldPublishesSpriteTest, UE_TEST_NAME_ROOT ".EditorWorldPublishesSprite"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassLightEditorWorldPublishesSpriteTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}

	const bool bPublishesSprite = SceneGraphMassLightTests::EditorWorldLightPublishesSprite();
	const int32 ActorCountBeforeScene = Fixture.CountActors();
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	TestEqual(TEXT("The Mass path spawns no actor in an editor world"), Fixture.CountActors(), ActorCountBeforeScene);
	TestNull(TEXT("The Mass path spawns no proxy light component"), Light->GetProxyLightComponent());

	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());
		UTEST_NOT_NULL(TEXT("Light fragment"), View.GetFragmentDataPtr<FMassLightFragment>());

		// The handle the sprite's hit proxy carries, which is what resolves a viewport click back to this entity.
		const FMassTypeElementFragment* TypeElementFragment = View.GetFragmentDataPtr<FMassTypeElementFragment>();
		UTEST_NOT_NULL(TEXT("Typed element fragment"), TypeElementFragment);
		TestTrue(TEXT("The typed element handle is set"), TypeElementFragment->TypeElementHandle.IsSet());

		const FMassEditorSpriteFragment* SpriteFragment = View.GetConstSharedFragmentDataPtr<FMassEditorSpriteFragment>();
		if (bPublishesSprite)
		{
			UTEST_NOT_NULL(TEXT("Editor sprite fragment"), SpriteFragment);
			TestNotNull(TEXT("The sprite carries the light class's editor icon"), SpriteFragment->Sprite.Get());

			UTEST_NOT_NULL(TEXT("Sprite visualization fragment"), View.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>());
		}
		else
		{
			// The editor draws its own icon, so the Mass sprite would be a second one.
			UTEST_NULL(TEXT("No editor sprite fragment while the editor draws the light icon"), SpriteFragment);
			TestNull(TEXT("No sprite visualization fragment while the editor draws the light icon")
				, View.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>());
		}
		// The mesh's fragment is the mesh publisher's alone; a light never authors it.
		TestNull(TEXT("No mesh visualization fragment"), View.GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>());
	}

	// Selection is published as fragment state instead of being pushed onto a proxy actor.
	// Only the sprite carries that state, so it is not checked while the editor draws the light icon.
	Light->SetRenderAsSelected(true);
	if (bPublishesSprite)
	{
		const FMassEditorSpriteVisualizationFragment* VisualizationFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child)
			.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();
		UTEST_NOT_NULL(TEXT("Sprite visualization fragment after selecting"), VisualizationFragment);
		TestTrue(TEXT("Selecting the light flips the sprite visualization fragment"), VisualizationFragment->bShouldRenderSelected != 0);
	}

	Light->SetRenderAsSelected(false);
	if (bPublishesSprite)
	{
		const FMassEditorSpriteVisualizationFragment* VisualizationFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child)
			.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();
		UTEST_NOT_NULL(TEXT("Sprite visualization fragment after deselecting"), VisualizationFragment);
		TestFalse(TEXT("Deselecting the light clears the sprite visualization fragment"), VisualizationFragment->bShouldRenderSelected != 0);
	}

	// Hiding in the editor hides the icon and, as hiding the proxy actor does on the actor path, stops the light itself.
	Light->SetHiddenInEditor(true);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		if (bPublishesSprite)
		{
			const FMassEditorSpriteVisualizationFragment* VisualizationFragment = View.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();
			UTEST_NOT_NULL(TEXT("Sprite visualization fragment after hiding"), VisualizationFragment);
			TestTrue(TEXT("Hiding the light flips the sprite visualization fragment"), VisualizationFragment->bHiddenInEditor != 0);
		}
		const FMassLightFragment* LightFragment = View.GetFragmentDataPtr<FMassLightFragment>();
		UTEST_NOT_NULL(TEXT("Light fragment after hiding"), LightFragment);
		TestFalse(TEXT("A hidden light no longer affects the world"), LightFragment->bAffectsWorld);
	}

	Light->SetHiddenInEditor(false);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		if (bPublishesSprite)
		{
			const FMassEditorSpriteVisualizationFragment* VisualizationFragment = View.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();
			UTEST_NOT_NULL(TEXT("Sprite visualization fragment after unhiding"), VisualizationFragment);
			TestFalse(TEXT("Unhiding the light clears the sprite visualization fragment"), VisualizationFragment->bHiddenInEditor != 0);
		}
		const FMassLightFragment* LightFragment = View.GetFragmentDataPtr<FMassLightFragment>();
		UTEST_NOT_NULL(TEXT("Light fragment after unhiding"), LightFragment);
		TestTrue(TEXT("An unhidden light affects the world again"), LightFragment->bAffectsWorld);
	}

	// The editor transform path removes and re-adds the entity on every drag step without re-pushing selection,
	// so the state must come back with the entity.
	Light->SetRenderAsSelected(true);
	UTEST_TRUE(TEXT("Removing the selected entity from the scene succeeds"), Child->RemoveFromParentNative());
	UTEST_TRUE(TEXT("Re-adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	if (bPublishesSprite)
	{
		const FMassEditorSpriteVisualizationFragment* VisualizationFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child)
			.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();
		UTEST_NOT_NULL(TEXT("Sprite visualization fragment after the re-add"), VisualizationFragment);
		TestTrue(TEXT("The re-added light is still published as selected"), VisualizationFragment->bShouldRenderSelected != 0);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightEditorWorldLateLightPublishesTypedElementTest, UE_TEST_NAME_ROOT ".EditorWorldLateLightPublishesTypedElement"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassLightEditorWorldLateLightPublishesTypedElementTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	// The level editor's add-component flow: the entity is already in the scene, so its Mass entity is built before the light contributes.
	// A transform component rather than the fixture's hand-staged transform fragment: the light creates one on initialization,
	// and two stagings of the same fragment type are an ownership conflict.
	verse::entity* Child = nullptr;
	if (!Fixture.CreateDetachedChildWith<verse::transform_component>(*this, Child))
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the transform-only entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The transform-only entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	TestNull(TEXT("A transform-only entity has no typed element fragment"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassTypeElementFragment>());

	verse::sphere_light_component* Light = Child->GetOrCreateComponentByType<verse::sphere_light_component>();
	UTEST_NOT_NULL(TEXT("The light component"), Light);
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity keeps its Mass representation"), View.IsValid());
	UTEST_NOT_NULL(TEXT("Light fragment"), View.GetFragmentDataPtr<FMassLightFragment>());
	if (SceneGraphMassLightTests::EditorWorldLightPublishesSprite())
	{
		UTEST_NOT_NULL(TEXT("Editor sprite fragment"), View.GetConstSharedFragmentDataPtr<FMassEditorSpriteFragment>());
	}
	else
	{
		// The editor draws its own icon, so the Mass sprite would be a second one.
		UTEST_NULL(TEXT("No editor sprite fragment while the editor draws the light icon"), View.GetConstSharedFragmentDataPtr<FMassEditorSpriteFragment>());
	}

	// A staged initialization fragment would never reach a built entity; the publish must write the live entity.
	const FMassTypeElementFragment* TypeElementFragment = View.GetFragmentDataPtr<FMassTypeElementFragment>();
	UTEST_NOT_NULL(TEXT("Typed element fragment on the live entity"), TypeElementFragment);
	TestTrue(TEXT("The typed element handle is set"), TypeElementFragment->TypeElementHandle.IsSet());

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightEditorWorldCleanupReleasesRenderStateTest, UE_TEST_NAME_ROOT ".EditorWorldCleanupReleasesRenderState"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassLightEditorWorldCleanupReleasesRenderStateTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sphere_light_component* Light = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(*this, Child);
	if (!Light)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the light entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// Driven through the executor rather than world ticks, as the mesh tests do.
	// The setup pass builds the light and sprite render state, the create pass adds both proxies to the scene.
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassSetupRenderStateProcessor"));
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassCreateRenderStateProcessor"));
	UTEST_NOT_NULL(TEXT("Setup pass processor"), SetupProcessor);
	UTEST_NOT_NULL(TEXT("Create pass processor"), CreateProcessor);
	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	UTEST_TRUE(TEXT("The light's create pass ran"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>());
	// The sprite is the entity's only primitive, so it is the one FScene's destructor check below can catch.
	// While the editor draws the light icon there is no sprite, and the light proxy is what the check covers.
	const bool bSpriteProxyCreated = UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassEditorSpriteSceneProxyCreatedTag>();
	if (SceneGraphMassLightTests::EditorWorldLightPublishesSprite())
	{
		UTEST_TRUE(TEXT("The sprite's create pass ran"), bSpriteProxyCreated);
	}
	else
	{
		UTEST_FALSE(TEXT("No sprite proxy while the editor draws the light icon"), bSpriteProxyCreated);
	}

	// Selected as a viewport click leaves it.
	Light->SetRenderAsSelected(true);

	// The entity stays in the scene, as a level change leaves it:
	// the world cleanup sweep must release every proxy before the scene is deleted.
	// FScene's destructor checks that no primitive remains,
	// so under a rendering RHI a leak is fatal on the render thread within the next frames.
	// NullRHI never creates a proxy.
	UTEST_TRUE(TEXT("Destroying the world succeeds"), Fixture.WorldWrapper.DestroyTestWorld(false));
	return true;
}
#endif // WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightDirectionalKeepsActorTest, UE_TEST_NAME_ROOT ".DirectionalKeepsActor", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightDirectionalKeepsActorTest::RunTest(const FString& Parameters)
{
	return SceneGraphMassLightTests::ExpectActorPath<verse::directional_light_component>(*this, /*bMassLightsEnabled*/ true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLightDisabledCVarKeepsActorTest, UE_TEST_NAME_ROOT ".DisabledCVarKeepsActor", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassLightDisabledCVarKeepsActorTest::RunTest(const FString& Parameters)
{
	return SceneGraphMassLightTests::ExpectActorPath<verse::sphere_light_component>(*this, /*bMassLightsEnabled*/ false);
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
