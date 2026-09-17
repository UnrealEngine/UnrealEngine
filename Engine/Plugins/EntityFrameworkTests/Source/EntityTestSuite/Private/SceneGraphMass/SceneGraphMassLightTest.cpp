// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/LightComponent.h"
#include "DirectionalLightEntityComponent.h"
#include "Engine/TextureLightProfile.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Light/MassEngineLightFragments.h"
#include "Mass/EntityView.h"
#include "Misc/App.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Lights"

/**
 * Entity-level coverage of the Mass light presentation.
 * A local light entering the scene carries MassEngine's light fragments and keeps them in step with its Verse setters.
 * Directional lights and the disabled console variable stay on the proxy-actor path.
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
	// The Mass processing phases, where the light render-state processors run, start with the world's play.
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

	// The created tag is the observable: a rebuild drops it for one tick, an in-place update never touches it.
	const auto TickAndHasProxyTag = [&Fixture, Child](const int32 TickCount)
	{
		for (int32 Index = 0; Index < TickCount; ++Index)
		{
			Fixture.WorldWrapper.TickTestWorld();
		}
		return UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>();
	};
	// One tick for the setup pass to add the render-state fragment, one for the create pass to add the proxy and the tag.
	UTEST_TRUE(TEXT("The light's proxy is created"), TickAndHasProxyTag(2));

	Light->SetIntensity(Eaccessor{}, 42.0);
	TestTrue(TEXT("An intensity change updates the proxy in place"), TickAndHasProxyTag(1));

	Light->SetSourceRadius(Eaccessor{}, 25.0);
	TestFalse(TEXT("A source radius change rebuilds the proxy"), TickAndHasProxyTag(1));
	TestTrue(TEXT("The rebuilt proxy is created on the following tick"), TickAndHasProxyTag(1));

	// A process that cannot render creates no proxy, so there a specular change has nothing to rebuild and reads like the in-place case above.
	if (FApp::CanEverRender())
	{
		Light->SetSpecularScale(Eaccessor{}, 0.5);
		TestFalse(TEXT("A specular scale change is radiance-only but the proxy only takes it at construction, so it rebuilds"), TickAndHasProxyTag(1));
		TestTrue(TEXT("The rebuilt proxy is created on the following tick"), TickAndHasProxyTag(1));
	}

	Light->Disable();
	TestFalse(TEXT("Disabling the light rebuilds"), TickAndHasProxyTag(1));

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
			Fixture.WorldWrapper.TickTestWorld();
		}
		return UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>();
	};
	UTEST_TRUE(TEXT("The light's proxy is created"), TickAndHasProxyTag(2));

	const FMassLightAssetsFragment* AssetsBefore = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>();
	UTEST_NOT_NULL(TEXT("The entity carries the const shared assets fragment"), AssetsBefore);
	TestNull(TEXT("No IES profile before the setter"), AssetsBefore->IESTexture.Get());

	// A transient profile resolves by path like a loaded asset, which is all the Verse texture wrapper needs.
	UTextureLightProfile* Profile = NewObject<UTextureLightProfile>(GetTransientPackage(), NAME_None, RF_Transient);
	Light->SetIESProfileTextureFromProfileTexture(Profile);
	TestFalse(TEXT("An asset change rebuilds the proxy"), TickAndHasProxyTag(1));
	const FMassLightAssetsFragment* AssetsAfter = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>();
	UTEST_NOT_NULL(TEXT("The entity still carries an assets fragment"), AssetsAfter);
	TestEqual(TEXT("The shared fragment was swapped for one holding the profile"), AssetsAfter->IESTexture.Get(), Profile);
	TestTrue(TEXT("The rebuilt proxy is created on the following tick"), TickAndHasProxyTag(1));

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
	Fixture.WorldWrapper.TickTestWorld();
	Fixture.WorldWrapper.TickTestWorld();
	UTEST_TRUE(TEXT("The light's proxy is created"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>());

	// The entity stays in the scene: this is the path where the component's own removal must strip what it published.
	UTEST_TRUE(TEXT("Removing the light component succeeds"), Child->RemoveComponent(Light));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity keeps its Mass representation"), View.IsValid());
	TestNull(TEXT("The light fragment is gone"), View.GetFragmentDataPtr<FMassLightFragment>());
	TestNull(TEXT("The radiance fragment is gone"), View.GetFragmentDataPtr<FMassLightRadianceFragment>());
	TestNull(TEXT("The influence fragment is gone"), View.GetFragmentDataPtr<FMassLightInfluenceFragment>());
	TestNull(TEXT("The const shared assets fragment is gone"), View.GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>());
	// The destroy observers strip the render state and defer the created tag removal to the next flush.
	Fixture.WorldWrapper.TickTestWorld();
	TestFalse(TEXT("The created tag is gone with the render state"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassLightSceneProxyCreatedTag>());

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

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
