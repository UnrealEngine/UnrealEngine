// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Bounded.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Enable"

// mesh_component Enable and Disable add the Mass implementation to the world and remove it while the entity stays in the scene,
// so a Disable then Enable round trip must restore the presentation.
namespace SceneGraphMassTests::Enable
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

static bool HasPresentation(const FMassEntityView& View)
{
	return View.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>() != nullptr
		&& View.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>() != nullptr;
}

static bool HasAnyPresentation(const FMassEntityView& View)
{
	return View.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>() != nullptr
		|| View.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>() != nullptr;
}

//-----------------------------------------------------------------------------
// Disable strips the presentation fragments and Enable must publish them again, ISM candidacy included.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEnableRoundTripTest, TEST_NAME_ROOT ".DisableEnableRoundTripRestoresPresentation", WorldTestFlags)
bool FSceneGraphMassEnableRoundTripTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	const FMassEntityView InitialView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The enabled mesh publishes its presentation"), HasPresentation(InitialView));
	UTEST_TRUE(TEXT("The enabled mesh is an ISM candidate"), InitialView.HasTag<FMassRenderISMCandidateTag>());

	MeshComponent->Disable();
	Fixture.EntityManager->FlushCommands();
	const FMassEntityView DisabledView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The disabled mesh keeps its Mass entity"), DisabledView.IsValid());
	UTEST_FALSE(TEXT("The disabled mesh carries no presentation"), HasAnyPresentation(DisabledView));
	UTEST_FALSE(TEXT("The disabled mesh is no ISM candidate"), DisabledView.HasTag<FMassRenderISMCandidateTag>());

	MeshComponent->Enable();
	Fixture.EntityManager->FlushCommands();
	const FMassEntityView ReenabledView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The re-enabled mesh publishes its presentation again"), HasPresentation(ReenabledView));
	UTEST_TRUE(TEXT("The re-enabled mesh is an ISM candidate again"), ReenabledView.HasTag<FMassRenderISMCandidateTag>());

	// A visual write while disabled must not publish behind Disable's back.
	MeshComponent->Disable();
	Fixture.EntityManager->FlushCommands();
	MeshComponent->SetIsVisible(Eaccessor{}, false);
	MeshComponent->SetIsVisible(Eaccessor{}, true);
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("A visibility write on the disabled mesh publishes nothing"), HasAnyPresentation(UE::SceneGraphAPI::Mass::GetEntityView(Child)));
	return true;
}

//-----------------------------------------------------------------------------
// A mesh disabled before it enters the scene never enters the world, so it renders nothing until Enable.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassStartsDisabledTest, TEST_NAME_ROOT ".StartsDisabledPublishesNothing", WorldTestFlags)
bool FSceneGraphMassStartsDisabledTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	MeshComponent->Disable();
	UTEST_TRUE(TEXT("Adding the disabled mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	const FMassEntityView DisabledView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The disabled mesh child still gets a Mass entity"), DisabledView.IsValid());
	UTEST_FALSE(TEXT("The mesh that starts disabled carries no presentation"), HasAnyPresentation(DisabledView));

	MeshComponent->Enable();
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("Enabling the mesh publishes its presentation"), HasPresentation(UE::SceneGraphAPI::Mass::GetEntityView(Child)));
	return true;
}

//-----------------------------------------------------------------------------
// RemoveFromWorld strips the delivered custom primitive data with the presentation, so re-entering the world must restore it.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEnableRestoresCustomPrimitiveDataTest, TEST_NAME_ROOT ".DisableEnableRoundTripRestoresCustomPrimitiveData", WorldTestFlags)
bool FSceneGraphMassEnableRestoresCustomPrimitiveDataTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableCustomPrimitiveData{UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	constexpr float AuthoredValue = 0.5f;
	Store->Data = {AuthoredValue};

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->FlushCustomPrimitiveDataToScene();
	UTEST_NOT_NULL(TEXT("The flush delivers the custom primitive data fragment")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());

	MeshComponent->Disable();
	Fixture.EntityManager->FlushCommands();
	UTEST_NULL(TEXT("The disabled mesh carries no custom primitive data fragment")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());

	MeshComponent->Enable();
	Fixture.EntityManager->FlushCommands();
	const FMassCustomPrimitiveDataFragment* Restored = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>();
	UTEST_NOT_NULL(TEXT("The re-enabled mesh carries the custom primitive data fragment again"), Restored);
	UTEST_EQUAL(TEXT("The restored fragment carries one slot"), Restored->Data.Data.Num(), 1);
	UTEST_EQUAL(TEXT("The restored fragment carries the delivered value"), Restored->Data.Data[0], AuthoredValue);
	return true;
}

//-----------------------------------------------------------------------------
// The component's store is what enters the world, like FMeshEntityComponentImpl, which reads it at every proxy creation.
// Data staged before scene entry is delivered without a flush, including on a mesh that starts disabled once it is enabled.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEnableDeliversStagedCustomPrimitiveDataTest, TEST_NAME_ROOT ".WorldEntryDeliversStagedCustomPrimitiveData", WorldTestFlags)
bool FSceneGraphMassEnableDeliversStagedCustomPrimitiveDataTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableCustomPrimitiveData{UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	constexpr float StagedValue = 0.75f;
	Store->Data = {StagedValue};

	MeshComponent->Disable();
	UTEST_TRUE(TEXT("Adding the disabled mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_NULL(TEXT("The disabled mesh carries no custom primitive data fragment")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());

	MeshComponent->Enable();
	Fixture.EntityManager->FlushCommands();
	const FMassCustomPrimitiveDataFragment* Delivered = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>();
	UTEST_NOT_NULL(TEXT("Entering the world delivers the staged data without a flush"), Delivered);
	UTEST_EQUAL(TEXT("The delivered fragment carries one slot"), Delivered->Data.Data.Num(), 1);
	UTEST_EQUAL(TEXT("The delivered fragment carries the staged value"), Delivered->Data.Data[0], StagedValue);
	return true;
}

//-----------------------------------------------------------------------------
// Enable goes through the detail mode gate like a scene add: a mesh above the world detail mode stays out of the world.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEnableHonorsDetailModeTest, TEST_NAME_ROOT ".EnableHonorsDetailMode", WorldTestFlags)
bool FSceneGraphMassEnableHonorsDetailModeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const SceneGraphTestFixtures::FScopedIntCVar LowWorldDetailMode{TEXT("r.DetailMode"), static_cast<int32>(Edetail_mode::Low)};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	MeshComponent->SetDetailMode(Edetail_mode::Epic);
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_FALSE(TEXT("A mesh above the world detail mode carries no presentation"), HasAnyPresentation(UE::SceneGraphAPI::Mass::GetEntityView(Child)));

	MeshComponent->Disable();
	MeshComponent->Enable();
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("Enabling a mesh above the world detail mode publishes nothing"), HasAnyPresentation(UE::SceneGraphAPI::Mass::GetEntityView(Child)));

	MeshComponent->SetDetailMode(Edetail_mode::Low);
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("Lowering the mesh detail mode publishes its presentation"), HasPresentation(UE::SceneGraphAPI::Mass::GetEntityView(Child)));
	return true;
}

//-----------------------------------------------------------------------------
// Outside the world the component answers bounds from its cache, which Enable seeds,
// so a mesh that started disabled keeps valid bounds once disabled again.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEnableSeedsBoundsTest, TEST_NAME_ROOT ".EnableSeedsCachedBounds", WorldTestFlags)
bool FSceneGraphMassEnableSeedsBoundsTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	MeshComponent->Disable();
	UTEST_TRUE(TEXT("Adding the disabled mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	MeshComponent->Enable();
	FBoundedBox EnabledBounds;
	MeshComponent->GetBoundedLocalBox(EnabledBounds);
	UTEST_TRUE(TEXT("The enabled mesh reports valid bounds"), EnabledBounds.bValid);

	MeshComponent->Disable();
	FBoundedBox DisabledBounds;
	MeshComponent->GetBoundedLocalBox(DisabledBounds);
	UTEST_TRUE(TEXT("The disabled mesh still reports valid bounds"), DisabledBounds.bValid);
	UTEST_TRUE(TEXT("The disabled mesh reports the bounds it had while enabled")
		, FBoundedBox::ToFBox(DisabledBounds).Equals(FBoundedBox::ToFBox(EnabledBounds)));
	return true;
}

} // namespace SceneGraphMassTests::Enable

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
