// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityTypedElementSupport.h"
#include "HitProxies.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "Templates/RefCounting.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Editor"

namespace SceneGraphMassTests::HitProxy
{

/**
 * Collects garbage, then has the registry destroy the typed elements the collected entities gave up.
 * That destruction is where the registry warns about an element something still references.
 * The registry runs it at the end of the engine frame, which a test only reaches after it tore its world down and flushed every holder away.
 */
static void CollectGarbageAndDestroyReleasedElements()
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
	{
		Registry->ProcessDeferredElementsToDestroy();
	}
}

/** Both tests assert on the warning total, so they count warnings even where the project suppresses them (bSuppressLogWarnings). */
class FWarningCountingTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	virtual bool SuppressLogWarnings() override
	{
		return false;
	}
};

} // namespace SceneGraphMassTests::HitProxy

// The hit proxies that carry the entity's typed element only exist with a scene to pick in, so the test is registered for a rendering RHI only.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FSceneGraphMassEditorWorldTeardownLeavesNoElementReferenceTest
	, SceneGraphMassTests::HitProxy::FWarningCountingTestBase, UE_TEST_NAME_ROOT ".WorldTeardownLeavesNoElementReference"
	, SceneGraphTestFixtures::EditorWorldTestFlags | EAutomationTestFlags::NonNullRHI)
bool FSceneGraphMassEditorWorldTeardownLeavesNoElementReferenceTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	// Entities earlier tests left behind are collected first, so their warnings stay out of this test's count.
	SceneGraphMassTests::HitProxy::CollectGarbageAndDestroyReleasedElements();

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// The test reads the proxy tag on the mesh's own entity, and AutoISM would give the proxy to a group entity instead.
	FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	{
		FSceneGraphGameWorldFixture Fixture;
		if (!Fixture.Initialize(*this, EWorldType::Editor))
		{
			return false;
		}

		verse::entity* Child = nullptr;
		verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
		if (!MeshComponent)
		{
			return false;
		}
		UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

		Fixture.WorldWrapper.GetTestWorld()->SendAllEndOfFrameUpdates();
		UTEST_TRUE(TEXT("The mesh's proxy, and with it its hit proxies, is created"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassSceneProxyCreatedTag>());

		// The mesh stays in the scene: a level change tears its world down with its content in place.
	}

	// The entity destroys its typed element when it is collected, and the registry warns about anything still holding the element by then.
	// The renderer may not have freed the mesh's hit proxies yet, so they must not be among the holders.
	const int32 WarningsBeforeCollection = ExecutionInfo.GetWarningTotal();
	SceneGraphMassTests::HitProxy::CollectGarbageAndDestroyReleasedElements();
	return TestEqual(TEXT("Collecting the entities of the torn down world logs no warning"), ExecutionInfo.GetWarningTotal(), WarningsBeforeCollection);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FSceneGraphMassHitProxyResolvesElementWhenPickedTest
	, SceneGraphMassTests::HitProxy::FWarningCountingTestBase, UE_TEST_NAME_ROOT ".HitProxyResolvesElementWhenPicked"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassHitProxyResolvesElementWhenPickedTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	// Entities earlier tests left behind are collected first, so their warnings stay out of this test's count.
	SceneGraphMassTests::HitProxy::CollectGarbageAndDestroyReleasedElements();

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());

	// The same proxy the render state creates for the mesh, built here because the scene's own are out of a test's reach.
	const TRefCountPtr<HHitProxy> HitProxy = new HTypeElementHandleHitProxy(*Fixture.EntityManager, View.GetEntity());
	{
		// Scoped, so the test's own handle is gone before the entity is collected below.
		const FTypedElementHandle EntityElement = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Child, /*bAllowCreate*/false);
		UTEST_TRUE(TEXT("The Mass mesh published the entity's typed element"), EntityElement.IsSet());
		UTEST_TRUE(TEXT("The proxy resolves the entity's element when picked"), HitProxy->GetElementHandle() == EntityElement);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	// The removal destroys the Mass entity through a deferred command.
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("A proxy that outlives its entity resolves to no element"), HitProxy->GetElementHandle().IsSet());

	// The proxy is still alive when the entity is collected and destroys its element.
	const TWeakObjectPtr<verse::entity> WeakChild(Child);
	const int32 WarningsBeforeCollection = ExecutionInfo.GetWarningTotal();
	SceneGraphMassTests::HitProxy::CollectGarbageAndDestroyReleasedElements();
	UTEST_FALSE(TEXT("The removed entity is collected"), WeakChild.IsValid());
	return TestEqual(TEXT("Collecting the entity while its proxy is alive logs no warning"), ExecutionInfo.GetWarningTotal(), WarningsBeforeCollection);
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
