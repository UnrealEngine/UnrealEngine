// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "ComponentReregisterContext.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "HAL/IConsoleManager.h"
#include "Light/MassEngineLightFragments.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SceneInterface.h"
#include "SphereLightEntityComponent.h"
#include "Sprite/MassEngineSpriteFragments.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Editor"

/**
 * UWorld::RecreateScene deletes the FScene the Mass proxies live in.
 * The reregister context around it unregisters every component first, but a Mass proxy is not a component.
 * Without the pre-recreate sweep the deleted scene fails its no-primitives check, and the later refresh reaches it through a stale scene-info pointer.
 * Under a rendering RHI either is fatal on the render thread within the flush that follows the recreate.
 * The sweep is observed through the created tags inside the reregister context, before its own refresh runs, so the test fails without the hook under any RHI.
 * PurgeScene installs a placeholder scene that drops every proxy, so the create pass must skip it until RestoreScene, which PurgedSceneDefersRenderState covers.
 * NullRHI never creates a proxy, so there the tests only observe the created tags.
 */
namespace SceneGraphMassSceneRecreateTests
{
	using namespace SceneGraphTestFixtures;

	/** One entity per kind of render state the binding table drives: a static mesh primitive, and a sphere light carrying the editor sprite. */
	struct FScenario
	{
		/** Pinned so the mesh takes the per-entity primitive path, whose create pass leaves a tag the test can observe. */
		FScopedBoolCVar MassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
		FScopedBoolCVar AutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
		FScopedBoolCVar MassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
		FSceneGraphGameWorldFixture Fixture;
		UMassProcessor* SetupProcessor = nullptr;
		UMassProcessor* CreateProcessor = nullptr;
		verse::entity* MeshEntity = nullptr;
		verse::entity* LightEntity = nullptr;

		/** Editor world with both entities in the scene and both passes ready to run, reporting and returning false on failure. */
		bool Initialize(FAutomationTestBase& Test)
		{
			if (!Fixture.Initialize(Test, EWorldType::Editor))
			{
				return false;
			}

			if (!Fixture.CreateDetachedMeshChild(Test, MeshEntity))
			{
				return false;
			}
			if (!Fixture.CreateDetachedChildWith<verse::sphere_light_component>(Test, LightEntity))
			{
				return false;
			}
			if (!Fixture.RootEntity->AddEntitiesNative({ MeshEntity, LightEntity }))
			{
				Test.AddError(TEXT("Adding the entities to the scene failed"));
				return false;
			}

			// Driven through the executor rather than world ticks: the test world does not tick.
			SetupProcessor = CreateRenderStateProcessor(Test, Fixture, TEXT("/Script/MassEngine.MassSetupRenderStateProcessor"));
			CreateProcessor = CreateRenderStateProcessor(Test, Fixture, TEXT("/Script/MassEngine.MassCreateRenderStateProcessor"));
			if (SetupProcessor == nullptr || CreateProcessor == nullptr)
			{
				return false;
			}

			// Said out loud so a green NullRHI run is not read as proof that the proxies left the scene.
			if (!FApp::CanEverRender())
			{
				Test.AddInfo(TEXT("No rendering RHI: no proxy is ever created, so only the created tags are observed and the scene checks cannot fire"));
			}
			return true;
		}

		UWorld* GetWorld() const
		{
			return Fixture.WorldWrapper.GetTestWorld();
		}

		void RunCreatePasses()
		{
			RunRenderStateProcessor(Fixture, SetupProcessor);
			RunRenderStateProcessor(Fixture, CreateProcessor);
		}

		/** light_component skips the editor sprite when the interactive tool framework draws the light icon itself. */
		static bool CarriesSprite()
		{
			const IConsoleVariable* const EnableITFVisualizerCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.EnableITFVisualizer"));
			return EnableITFVisualizerCVar == nullptr || !EnableITFVisualizerCVar->GetBool();
		}

		/** Whether every kind's create pass has tagged its entity, which is all NullRHI lets the test observe. */
		bool HasCreatedTags() const
		{
			const FMassEntityView MeshView = UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity);
			const FMassEntityView LightView = UE::SceneGraphAPI::Mass::GetEntityView(LightEntity);
			return MeshView.IsValid() && LightView.IsValid()
				&& MeshView.HasTag<FMassSceneProxyCreatedTag>()
				&& LightView.HasTag<FMassLightSceneProxyCreatedTag>()
				&& (!CarriesSprite() || LightView.HasTag<FMassEditorSpriteSceneProxyCreatedTag>());
		}

		/** Whether both entities are live in Mass with no kind's created tag, the state a skipped create pass leaves them in. */
		bool HasNoCreatedTags() const
		{
			const FMassEntityView MeshView = UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity);
			const FMassEntityView LightView = UE::SceneGraphAPI::Mass::GetEntityView(LightEntity);
			return MeshView.IsValid() && LightView.IsValid()
				&& !MeshView.HasTag<FMassSceneProxyCreatedTag>()
				&& !LightView.HasTag<FMassLightSceneProxyCreatedTag>()
				&& !LightView.HasTag<FMassEditorSpriteSceneProxyCreatedTag>();
		}

		/** The Mass entities behind the two scene-graph entities at the time of the call. */
		struct FMassHandles
		{
			FMassEntityHandle Mesh;
			FMassEntityHandle Light;
		};

		/**
		 * The reregister context around a scene recreation takes the scene-graph entities out of the scene, which consumes their scene-graph state at once
		 * but only defers the destruction of their Mass entities.
		 * Inside the context GetEntityView is therefore unset while the Mass entities still carry the proxies, so the sweep is observed through these handles.
		 */
		FMassHandles CaptureMassHandles() const
		{
			return { UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity).GetEntity(), UE::SceneGraphAPI::Mass::GetEntityView(LightEntity).GetEntity() };
		}

		/**
		 * Whether the pre-recreate sweep cleared the tags it can clear on the captured Mass entities.
		 * The light kind clears its tag whether or not a proxy existed.
		 * The primitive kinds clear theirs only when a proxy was destroyed, which NullRHI never creates.
		 */
		bool SweepClearedTags(const FMassHandles& Handles) const
		{
			const FMassEntityView MeshView = FMassEntityView::TryMakeView(*Fixture.EntityManager, Handles.Mesh);
			const FMassEntityView LightView = FMassEntityView::TryMakeView(*Fixture.EntityManager, Handles.Light);
			if (!MeshView.IsSet() || !LightView.IsSet() || LightView.HasTag<FMassLightSceneProxyCreatedTag>())
			{
				return false;
			}
			if (!FApp::CanEverRender())
			{
				return true;
			}
			return !MeshView.HasTag<FMassSceneProxyCreatedTag>()
				&& (!CarriesSprite() || !LightView.HasTag<FMassEditorSpriteSceneProxyCreatedTag>());
		}
	};
} // namespace SceneGraphMassSceneRecreateTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassSceneRecreateRebuildsRenderStateTest, UE_TEST_NAME_ROOT ".RecreateSceneRebuildsRenderState"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassSceneRecreateRebuildsRenderStateTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassSceneRecreateTests;

	FScenario Scenario;
	if (!Scenario.Initialize(*this))
	{
		return false;
	}

	Scenario.RunCreatePasses();
	UTEST_TRUE(TEXT("Every kind's create pass ran before the recreate"), Scenario.HasCreatedTags());
	const FScenario::FMassHandles Handles = Scenario.CaptureMassHandles();

	// The production sequence: every RecreateScene caller wraps it in the reregister context, whose destruction runs the refresh sweep.
	// A bare RecreateScene would also trip FScene::Release's once-per-process ensure on the still-registered components of the test world.
	{
		FGlobalComponentReregisterContext ReregisterContext;
		Scenario.GetWorld()->RecreateScene();
		// Checked before the context's own sweep runs, so only the pre-recreate sweep can have cleared the tags.
		UTEST_TRUE(TEXT("The pre-recreate sweep cleared the created tags while the old scene was still there"), Scenario.SweepClearedTags(Handles));
	}
	// The old scene is deleted on the render thread, so its no-primitives check fires there rather than on return.
	FlushRenderingCommands();

	Scenario.RunCreatePasses();
	UTEST_TRUE(TEXT("Every kind's create pass ran again into the new scene"), Scenario.HasCreatedTags());

	UTEST_TRUE(TEXT("Destroying the world succeeds"), Scenario.Fixture.WorldWrapper.DestroyTestWorld(false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPurgedSceneDefersRenderStateTest, UE_TEST_NAME_ROOT ".PurgedSceneDefersRenderState"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassPurgedSceneDefersRenderStateTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassSceneRecreateTests;

	// PurgeScene is a no-op unless the CVar is on, and only an editor-type world accepts it.
	FScopedIntCVar PurgeEditorScene{TEXT("r.PurgeEditorSceneDuringPIE"), 1};
	FScenario Scenario;
	if (!Scenario.Initialize(*this))
	{
		return false;
	}

	Scenario.RunCreatePasses();
	UTEST_TRUE(TEXT("Every kind's create pass ran before the purge"), Scenario.HasCreatedTags());

	UWorld* World = Scenario.GetWorld();
	World->PurgeScene();
	// A failed check below must not leave the world purged.
	ON_SCOPE_EXIT
	{
		if (World->bPurgedScene)
		{
			World->RestoreScene();
			FlushRenderingCommands();
		}
	};
	FlushRenderingCommands();
	UTEST_TRUE(TEXT("The world records the purge"), World->bPurgedScene);
	UTEST_NOT_NULL(TEXT("A purged world keeps a placeholder scene"), World->Scene);
	UTEST_NULL(TEXT("The placeholder has no render scene"), World->Scene->GetRenderScene());

	// A placeholder scene drops every proxy it is handed, so the create pass must leave the entities alone until the scene is restored.
	// The reregister context inside PurgeScene re-adds the scene-graph entities, so these are fresh Mass entities with no created tag yet.
	Scenario.RunCreatePasses();
	UTEST_TRUE(TEXT("The create pass skips a purged scene"), Scenario.HasNoCreatedTags());

	World->RestoreScene();
	FlushRenderingCommands();
	UTEST_FALSE(TEXT("The world records the restore"), World->bPurgedScene);

	Scenario.RunCreatePasses();
	UTEST_TRUE(TEXT("Every kind's create pass ran into the restored scene"), Scenario.HasCreatedTags());

	UTEST_TRUE(TEXT("Destroying the world succeeds"), Scenario.Fixture.WorldWrapper.DestroyTestWorld(false));
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
