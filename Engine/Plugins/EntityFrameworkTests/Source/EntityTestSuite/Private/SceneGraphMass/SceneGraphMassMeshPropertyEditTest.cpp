// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "Mass/Processor.h"
#include "MeshEntityComponent.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/App.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "StaticMeshCompiler.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Editor"

/**
 * Editing a property of a static mesh in its editor runs UStaticMesh::PreEditChange,
 * which tears down every user of the mesh through IPrimitiveComponent::DestroyRenderState with no paired creation,
 * then PostEditChangeProperty, whose build only recreates the users the editor's mesh-to-component lookup still knows.
 * A Mass helper leaves that lookup with its proxy, so no engine sweep brings the proxy back:
 * the dirty and create passes have to.
 * The rebuilt proxy must carry the edited mesh's bounds rather than the ones cached at setup.
 * The teardown only reaches users with a proxy, which NullRHI never creates, so the test needs a rendering RHI.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMeshPropertyEditRebuildsRenderStateTest, UE_TEST_NAME_ROOT ".MeshPropertyEditRebuildsRenderState"
	, SceneGraphTestFixtures::EditorWorldTestFlags)

/**
 * CreateProcessorByPath for a signal processor,
 * outered to the test world so its subscription targets the world's signal subsystem.
 */
static UMassProcessor* CreateSignalProcessorByPath(FAutomationTestBase& Test, SceneGraphTestFixtures::FSceneGraphGameWorldFixture& Fixture, const TCHAR* ClassPath)
{
	UClass* ProcessorClass = FindObject<UClass>(nullptr, ClassPath);
	if (!ProcessorClass)
	{
		Test.AddError(FString::Printf(TEXT("Processor class %s was not found"), ClassPath));
		return nullptr;
	}
	UMassProcessor* Processor = NewObject<UMassProcessor>(Fixture.WorldWrapper.GetTestWorld(), ProcessorClass, NAME_None, RF_Transient);
	Processor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());
	return Processor;
}

bool FSceneGraphMassMeshPropertyEditRebuildsRenderStateTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering RHI: no proxy is ever created, so the edit tears nothing down and the test is skipped"));
		return true;
	}

	// Pinned so the mesh takes the per-entity primitive path, whose create pass leaves a tag the test can observe.
	FScopedBoolCVar MassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FScopedBoolCVar AutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	// The edit rebuilds the mesh, so it runs on a transient copy rather than on the shared engine cube.
	UStaticMesh* EngineCube = LoadObject<UStaticMesh>(nullptr, CubeMeshAssetPath);
	UTEST_NOT_NULL(TEXT("The engine cube loads"), EngineCube);
	const FName MeshName = MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("EditedCube"));
	UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(EngineCube, GetTransientPackage(), MeshName);
	Mesh->Build(/*bInSilent*/true);
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
	UTEST_TRUE(TEXT("The copy has render data before the edit"), Mesh->AreRenderingResourcesInitialized());

	verse::entity* MeshEntity = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedChildWith<verse::mesh_component>(*this, MeshEntity);
	if (MeshComponent == nullptr || !BindStaticMesh(*this, MeshComponent, *Mesh->GetPathName()))
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ MeshEntity }));

	// Driven through the executor rather than world ticks: the test world does not tick.
	// The dirty pass exists before the edit so it is subscribed when the teardown signals the entity.
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassSetupRenderStateProcessor"));
	UMassProcessor* DirtyUpdateProcessor = CreateSignalProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassRenderStateDirtyUpdateProcessor"));
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, TEXT("/Script/MassEngine.MassCreateRenderStateProcessor"));
	if (SetupProcessor == nullptr || DirtyUpdateProcessor == nullptr || CreateProcessor == nullptr)
	{
		return false;
	}
	const auto RunRenderStatePasses = [&Fixture, SetupProcessor, DirtyUpdateProcessor, CreateProcessor]()
	{
		RunProcessor(Fixture, SetupProcessor);
		RunProcessor(Fixture, DirtyUpdateProcessor);
		RunProcessor(Fixture, CreateProcessor);
	};
	const auto HasCreatedTag = [MeshEntity]()
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity);
		return View.IsValid() && View.HasTag<FMassSceneProxyCreatedTag>();
	};
	const auto GetHelper = [MeshEntity]() -> const FMassPrimitiveRenderStateHelper*
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(MeshEntity);
		const FMassPrimitiveRenderStateFragment* RenderStateFragment = View.IsValid() ? View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>() : nullptr;
		return RenderStateFragment != nullptr && RenderStateFragment->HasRenderStateHelper()
			? &RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>()
			: nullptr;
	};
	const auto HasProxy = [GetHelper]()
	{
		const FMassPrimitiveRenderStateHelper* Helper = GetHelper();
		return Helper != nullptr && Helper->IsRenderStateCreated();
	};
	// The world bounds the proxy was published with, against the mesh's current bounds in the entity's pose.
	// Origin and extent both: an extension on one corner moves the center as well as the size.
	const auto PublishedBoundsMatchMesh = [GetHelper, Mesh]()
	{
		const FMassPrimitiveRenderStateHelper* Helper = GetHelper();
		if (Helper == nullptr)
		{
			return false;
		}
		const FBoxSphereBounds MeshBounds = Mesh->GetBounds().TransformBy(Helper->GetTransform());
		return Helper->GetBounds().Origin.Equals(MeshBounds.Origin, UE_KINDA_SMALL_NUMBER)
			&& Helper->GetBounds().BoxExtent.Equals(MeshBounds.BoxExtent, UE_KINDA_SMALL_NUMBER);
	};

	RunRenderStatePasses();
	UTEST_TRUE(TEXT("The create pass gave the mesh a proxy before the edit"), HasProxy());
	UTEST_TRUE(TEXT("The created proxy is tagged"), HasCreatedTag());
	UTEST_TRUE(TEXT("The proxy was published with the mesh bounds"), PublishedBoundsMatchMesh());
	const FVector PreEditExtent = Mesh->GetBounds().BoxExtent;

	// The mesh editor's details panel: PreEditChange, the property write, PostEditChangeProperty.
	// A bounds extension, so the rebuilt proxy can only match the mesh by reading it again.
	FProperty* BoundsExtensionProperty = UStaticMesh::StaticClass()->FindPropertyByName(UStaticMesh::GetPositiveBoundsExtensionName());
	UTEST_NOT_NULL(TEXT("The positive bounds extension property resolves"), BoundsExtensionProperty);
	Mesh->PreEditChange(BoundsExtensionProperty);
	// Non-returning, so a failure still reports whether the proxy comes back below.
	TestFalse(TEXT("The edit's teardown destroyed the proxy"), HasProxy());
	TestFalse(TEXT("The teardown left the entity for the create pass"), HasCreatedTag());
	constexpr double BoundsExtension = 200.0;
	constexpr double HalfExtentGrowth = BoundsExtension * 0.5;
	Mesh->SetPositiveBoundsExtension(FVector(BoundsExtension));
	FPropertyChangedEvent PropertyChangedEvent(BoundsExtensionProperty);
	Mesh->PostEditChangeProperty(PropertyChangedEvent);
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
	UTEST_TRUE(TEXT("The rebuild restored the render data"), Mesh->AreRenderingResourcesInitialized());
	UTEST_TRUE(TEXT("The edit grew the mesh bounds by half the extension")
		, FMath::IsNearlyEqual(Mesh->GetBounds().BoxExtent.X, PreEditExtent.X + HalfExtentGrowth, UE_KINDA_SMALL_NUMBER));

	RunRenderStatePasses();
	UTEST_TRUE(TEXT("The passes rebuilt the proxy after the edit"), HasProxy());
	UTEST_TRUE(TEXT("The rebuilt proxy is tagged"), HasCreatedTag());
	UTEST_TRUE(TEXT("The rebuilt proxy was published with the edited mesh bounds"), PublishedBoundsMatchMesh());

	UTEST_TRUE(TEXT("Destroying the world succeeds"), Fixture.WorldWrapper.DestroyTestWorld(false));
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
