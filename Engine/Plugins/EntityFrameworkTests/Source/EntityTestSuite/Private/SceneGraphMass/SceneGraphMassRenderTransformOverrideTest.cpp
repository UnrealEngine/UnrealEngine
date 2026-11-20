// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityTestUtils.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Processor.h"
#include "Mass/TestableEnsures.h"
#include "MassEngineTypes.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "TransformEntityComponent.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.RenderTransformOverride"

// The render transform override lives on mesh_component and the render offset comes from the world's movement handler,
// while the simulated pose stays untouched.
namespace SceneGraphMassTests::RenderTransformOverride
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

static const TCHAR* BatchingProcessorClassPath = TEXT("/Script/MassEngine.MassInstantiateStaticMeshAndCreateISMRenderStateProcessor");
static const TCHAR* SetupProcessorClassPath = TEXT("/Script/MassEngine.MassSetupRenderStateProcessor");
static const TCHAR* DirtyInstanceProcessorClassPath = TEXT("/Script/MassEngine.MassDirtyRenderISMInstanceProcessor");
static const TCHAR* DirtyUpdateProcessorClassPath = TEXT("/Script/MassEngine.MassRenderStateDirtyUpdateProcessor");

// Far from the fixture's simulated pose and rotated, so a drawn pose that fell back to the simulated one cannot pass by coincidence.
static const FTransform OverrideTransform{FQuat(FVector::UpVector, UE_HALF_PI), FVector(5000.0, -3000.0, 750.0)};

// A smoothing offset: a world translation, and a rotation about the drawn pose.
static const FVector OffsetTranslation(0.0, 0.0, 120.0);
static const FQuat OffsetRotation(FVector::ForwardVector, UE_PI / 8.0);

/** The pose the offset draws over a base pose, written out independently of UE::MassEngine::Mesh::ApplyRenderOffset. */
static FTransform OffsetPose(const FTransform& BasePose)
{
	FTransform Pose = BasePose;
	Pose.SetLocation(BasePose.GetLocation() + OffsetTranslation);
	Pose.SetRotation((OffsetRotation * BasePose.GetRotation()).GetNormalized());
	return Pose;
}

/**
 * Has the handler draw Transform at the offset pose over SimulatedTransform.
 * A handler that fades a correction out of view draws a transform away from where it is simulated the same way.
 */
static void DrawAtOffsetPose(FEntityTestHelpers::FScopedRenderOffsetHandler& Handler, const verse::transform_component* Transform, const FTransform& SimulatedTransform)
{
	Handler.Drawn = Transform;
	// The handler draws the pose it is given, moved by its offset: the whole offset pose goes in the pose.
	Handler.Simulated = OffsetPose(SimulatedTransform);
	Handler.Offset = FVector::ZeroVector;
}

static verse::material* CreateWrappedSlotMaterial(const bool bTwoSided)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
	Material->TwoSided = bTwoSided;

	verse::material* Wrapper = NewObject<verse::material>(Material, NAME_None, RF_Transient);
	Wrapper->SetAssetPath(Material->GetPathName());
	return Wrapper;
}

static UMassProcessor* CreateSignalProcessorByPath(FAutomationTestBase& Test, FSceneGraphMassTestFixture& Fixture, const TCHAR* ClassPath)
{
	// Outered to the test world so the signal subscription made at initialization targets the world's signal subsystem.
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

/** The matrix the entity's ISM slot holds, or nullptr when the entity is not linked into a group. */
static const FMatrix* FindInstanceSlotMatrix(FSceneGraphMassTestFixture& Fixture, TNotNull<const verse::entity*> Child)
{
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	const FMassRenderISMInstanceFragment* InstanceFragment = View.GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	const FMassRenderISMLinkFragment* LinkFragment = View.GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	if (!InstanceFragment || !LinkFragment || InstanceFragment->InstanceIndex == INDEX_NONE)
	{
		return nullptr;
	}
	const FMassRenderISMFragment& ISMFragment = FMassEntityView(*Fixture.EntityManager, LinkFragment->LinkedEntityHandle).GetFragmentData<FMassRenderISMFragment>();
	return &ISMFragment.PerInstanceSMData[InstanceFragment->InstanceIndex].Transform;
}

//-----------------------------------------------------------------------------
// Setting the override on a live Mass mesh stages it as a fragment and leaves FTransformFragment, GetTransform() and the gameplay bounds on the simulated pose.
// Clearing it removes the fragment, so the entity draws its simulated pose again.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideFragmentTest, TEST_NAME_ROOT ".StagesFragmentAndKeepsSimulatedPose", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideFragmentTest::RunTest(const FString& Parameters)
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
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();
	FBoundedBox SimulatedBounds;
	MeshComponent->GetBoundedGlobalBox(SimulatedBounds);

	MeshComponent->SetRenderTransformOverride(OverrideTransform);

	const FMassEntityView OverriddenView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The overridden entity is still valid"), OverriddenView.IsValid());
	const FMassRenderTransformOverrideFragment* OverrideFragment = OverriddenView.GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_NOT_NULL(TEXT("The override is staged as a fragment"), OverrideFragment);
	UTEST_TRUE(TEXT("The fragment carries the override"), OverrideFragment->bOverrideTransform && OverrideFragment->Transform.Equals(OverrideTransform));
	UTEST_FALSE(TEXT("The fragment carries no offset"), OverrideFragment->bApplyOffset);
	UTEST_TRUE(TEXT("FTransformFragment keeps the simulated pose"), OverriddenView.GetFragmentData<FTransformFragment>().GetTransform().Equals(SimulatedTransform));
	UTEST_TRUE(TEXT("GetTransform keeps the simulated pose"), MeshComponent->GetTransform().Equals(SimulatedTransform));
	UTEST_TRUE(TEXT("GetRenderTransform returns the override"), MeshComponent->GetRenderTransform().Equals(OverrideTransform));

	FBoundedBox OverriddenBounds;
	MeshComponent->GetBoundedGlobalBox(OverriddenBounds);
	UTEST_TRUE(TEXT("The gameplay bounds keep the simulated pose"), FBoundedBox::ToFBox(OverriddenBounds).Equals(FBoundedBox::ToFBox(SimulatedBounds)));

	MeshComponent->ClearRenderTransformOverride();

	UTEST_NULL(TEXT("Clearing the override removes the fragment"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>());
	UTEST_TRUE(TEXT("GetRenderTransform falls back to the simulated pose"), MeshComponent->GetRenderTransform().Equals(SimulatedTransform));
	return true;
}

//-----------------------------------------------------------------------------
// A scene removal strips the presentation fragments and drops the Mass entity.
// The override is component state, so the re-add stages it again.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideReAddTest, TEST_NAME_ROOT ".SurvivesSceneReAdd", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideReAddTest::RunTest(const FString& Parameters)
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
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	MeshComponent->SetRenderTransformOverride(OverrideTransform);
	UTEST_NOT_NULL(TEXT("The live entity carries the override before the re-add")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>());

	UTEST_TRUE(TEXT("Removing the mesh child from the scene succeeds"), Fixture.RootEntity->RemoveEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("Adding the mesh child back to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassEntityView RebuiltView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The re-add rebuilds the Mass entity"), RebuiltView.IsValid());
	const FMassRenderTransformOverrideFragment* OverrideFragment = RebuiltView.GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt entity carries the override"), OverrideFragment);
	UTEST_TRUE(TEXT("The rebuilt fragment carries the override"), OverrideFragment->bOverrideTransform && OverrideFragment->Transform.Equals(OverrideTransform));
	return true;
}

//-----------------------------------------------------------------------------
// On the per-mesh primitive path, the render state built by the setup pass draws the override and bounds it for culling,
// and the helper follows a later override change through the fragment without a rebuild.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverridePerMeshTest, TEST_NAME_ROOT ".PerMeshPrimitiveDrawsOverride", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverridePerMeshTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// Keeps the mesh off the ISM candidacy, so the setup pass is the one that builds its render state.
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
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
	MeshComponent->SetRenderTransformOverride(OverrideTransform);

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	if (!SetupProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = View.GetFragmentDataPtr<FMassRenderPrimitiveFragment>();
	const FMassPrimitiveRenderStateFragment* RenderStateFragment = View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
	UTEST_NOT_NULL(TEXT("The setup pass builds the primitive fragment"), RenderPrimitiveFragment);
	UTEST_NOT_NULL(TEXT("The setup pass builds the render state fragment"), RenderStateFragment);
	UTEST_TRUE(TEXT("The render state fragment holds a helper"), RenderStateFragment->HasRenderStateHelper());

	const FBoxSphereBounds ExpectedWorldBounds = RenderPrimitiveFragment->LocalBounds.TransformBy(OverrideTransform);
	UTEST_TRUE(TEXT("The world bounds follow the drawn pose"), RenderPrimitiveFragment->WorldBounds.Origin.Equals(ExpectedWorldBounds.Origin));

	const FMassPrimitiveRenderStateHelper& Helper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
	UTEST_TRUE(TEXT("The helper draws the override"), Helper.GetRenderMatrix().Equals(OverrideTransform.ToMatrixWithScale()));

	// GetRenderMatrix recomputes on every call, so the world bounds are what prove the change signal reached the dirty pass.
	UMassProcessor* DirtyUpdateProcessor = CreateSignalProcessorByPath(*this, Fixture, DirtyUpdateProcessorClassPath);
	if (!DirtyUpdateProcessor)
	{
		return false;
	}
	const FTransform MovedOverride(FQuat::Identity, FVector(-1200.0, 400.0, 90.0));
	MeshComponent->SetRenderTransformOverride(MovedOverride);
	UTEST_TRUE(TEXT("The helper follows a changed override"), Helper.GetRenderMatrix().Equals(MovedOverride.ToMatrixWithScale()));
	RunProcessor(Fixture, DirtyUpdateProcessor);
	UTEST_TRUE(TEXT("The dirty pass moves the world bounds to the changed override"),
		RenderPrimitiveFragment->WorldBounds.Origin.Equals(RenderPrimitiveFragment->LocalBounds.TransformBy(MovedOverride).Origin));

	MeshComponent->ClearRenderTransformOverride();
	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();
	UTEST_TRUE(TEXT("The helper draws the simulated pose once the override is cleared"), Helper.GetRenderMatrix().Equals(SimulatedTransform.ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// While the world's movement handler draws an entity away from where it is simulated, a render signal of its transform has the mesh stage that as the fragment's offset.
// The mesh stages it at the end of the frame, from the node the transform changed connector signals.
// The offset composes over the simulated pose, on the component and on the per-mesh primitive path.
// It rides the live pose: a simulated move under an offset is drawn with the offset still applied.
// Gameplay bounds keep the simulated pose, and the render signal that ends the offset clears it.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderOffsetPerMeshTest, TEST_NAME_ROOT ".OffsetComposesOverSimulatedPose", WorldTestFlags)
bool FSceneGraphMassRenderOffsetPerMeshTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// Keeps the mesh off the ISM candidacy, so the setup pass is the one that builds its render state.
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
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
	// The node the mesh registered at world entry is placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();
	FBoundedBox SimulatedBounds;
	MeshComponent->GetBoundedGlobalBox(SimulatedBounds);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform"), TransformComponent);
	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	DrawAtOffsetPose(Handler, TransformComponent, SimulatedTransform);
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The offset counts as a render pose override"), MeshComponent->HasRenderPoseOverride());
	UTEST_TRUE(TEXT("GetRenderTransform composes the offset over the simulated pose"), MeshComponent->GetRenderTransform().Equals(OffsetPose(SimulatedTransform)));
	UTEST_TRUE(TEXT("GetTransform keeps the simulated pose"), MeshComponent->GetTransform().Equals(SimulatedTransform));
	FBoundedBox OffsetBounds;
	MeshComponent->GetBoundedGlobalBox(OffsetBounds);
	UTEST_TRUE(TEXT("The gameplay bounds keep the simulated pose"), FBoundedBox::ToFBox(OffsetBounds).Equals(FBoundedBox::ToFBox(SimulatedBounds)));

	const FMassRenderTransformOverrideFragment* OffsetFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_NOT_NULL(TEXT("The offset is staged as a fragment"), OffsetFragment);
	UTEST_TRUE(TEXT("The fragment carries the offset"), OffsetFragment->bApplyOffset
		&& OffsetFragment->OffsetTranslation.Equals(OffsetTranslation) && OffsetFragment->OffsetRotation.Equals(OffsetRotation));
	UTEST_FALSE(TEXT("The fragment carries no override"), OffsetFragment->bOverrideTransform);

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	if (!SetupProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = View.GetFragmentDataPtr<FMassRenderPrimitiveFragment>();
	const FMassPrimitiveRenderStateFragment* RenderStateFragment = View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
	UTEST_NOT_NULL(TEXT("The setup pass builds the primitive fragment"), RenderPrimitiveFragment);
	UTEST_NOT_NULL(TEXT("The setup pass builds the render state fragment"), RenderStateFragment);
	UTEST_TRUE(TEXT("The render state fragment holds a helper"), RenderStateFragment->HasRenderStateHelper());
	const FBoxSphereBounds ExpectedWorldBounds = RenderPrimitiveFragment->LocalBounds.TransformBy(OffsetPose(SimulatedTransform));
	UTEST_TRUE(TEXT("The world bounds follow the offset pose"), RenderPrimitiveFragment->WorldBounds.Origin.Equals(ExpectedWorldBounds.Origin));

	const FMassPrimitiveRenderStateHelper& Helper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
	UTEST_TRUE(TEXT("The helper draws the offset over the simulated pose"), Helper.GetRenderMatrix().Equals(OffsetPose(SimulatedTransform).ToMatrixWithScale()));

	const FTransform MovedSimulatedTransform(SimulatedTransform.GetRotation(), SimulatedTransform.GetLocation() + FVector(300.0, -200.0, 0.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MovedSimulatedTransform);
	UTEST_TRUE(TEXT("The helper draws the offset over a moved simulated pose"), Helper.GetRenderMatrix().Equals(OffsetPose(MovedSimulatedTransform).ToMatrixWithScale()));

	Handler.Drawn = nullptr;
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_FALSE(TEXT("Nothing overrides the drawn pose once the handler draws the entity where it is simulated"), MeshComponent->HasRenderPoseOverride());
	const FMassRenderTransformOverrideFragment* ClearedFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_TRUE(TEXT("The render signal that ends the offset clears it"), ClearedFragment == nullptr || !ClearedFragment->bApplyOffset);
	UTEST_TRUE(TEXT("The helper draws the simulated pose once the offset is cleared"), Helper.GetRenderMatrix().Equals(MovedSimulatedTransform.ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// A render transform override is drawn as it is while the world's movement handler draws the entity away from where it is simulated:
// no offset composes over it, whichever of the two came first, as mesh_component::GetRenderTransform answers.
// Once the override is cleared, the offset is drawn again at once.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderOverrideWithoutOffsetTest, TEST_NAME_ROOT ".OverrideIsDrawnWithoutOffset", WorldTestFlags)
bool FSceneGraphMassRenderOverrideWithoutOffsetTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// Keeps the mesh off the ISM candidacy, so the setup pass is the one that builds its render state.
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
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
	// The node the mesh registered at world entry is placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform"), TransformComponent);
	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	if (!SetupProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);
	const FMassPrimitiveRenderStateFragment* RenderStateFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
	UTEST_NOT_NULL(TEXT("The setup pass builds the render state fragment"), RenderStateFragment);
	UTEST_TRUE(TEXT("The render state fragment holds a helper"), RenderStateFragment->HasRenderStateHelper());
	// The helper outlives the archetype changes below, which move the fragment that points at it.
	const FMassPrimitiveRenderStateHelper& Helper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();

	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	DrawAtOffsetPose(Handler, TransformComponent, SimulatedTransform);
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The helper draws the offset over the simulated pose"), Helper.GetRenderMatrix().Equals(OffsetPose(SimulatedTransform).ToMatrixWithScale()));

	MeshComponent->SetRenderTransformOverride(OverrideTransform);
	UTEST_TRUE(TEXT("GetRenderTransform answers the override alone"), MeshComponent->GetRenderTransform().Equals(OverrideTransform));
	UTEST_TRUE(TEXT("The helper draws the override with no offset over it"), Helper.GetRenderMatrix().Equals(OverrideTransform.ToMatrixWithScale()));

	// A fade goes on signaling under the override.
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("A render signal under the override leaves it drawn alone"), Helper.GetRenderMatrix().Equals(OverrideTransform.ToMatrixWithScale()));

	MeshComponent->ClearRenderTransformOverride();
	UTEST_TRUE(TEXT("The helper draws the offset again as soon as the override is cleared"), Helper.GetRenderMatrix().Equals(OffsetPose(SimulatedTransform).ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// On the auto-ISM path, a RenderTransformChanged raised by the override rewrites the instance slot in place,
// and clearing the override writes the simulated pose back into the same slot.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideISMSlotTest, TEST_NAME_ROOT ".ISMSlotDrawsOverride", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideISMSlotTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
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
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(/*bTwoSided*/false), 0);

	UMassProcessor* DirtyProcessor = CreateSignalProcessorByPath(*this, Fixture, DirtyInstanceProcessorClassPath);
	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!DirtyProcessor || !BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);

	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();
	const FMatrix* BatchedSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The mesh batches into an ISM group"), BatchedSlot);
	UTEST_TRUE(TEXT("The batched slot holds the simulated pose"), BatchedSlot->Equals(SimulatedTransform.ToMatrixWithScale()));
	const int32 InstanceIndexBeforeOverride = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FMassRenderISMInstanceFragment>().InstanceIndex;

	MeshComponent->SetRenderTransformOverride(OverrideTransform);
	RunProcessor(Fixture, DirtyProcessor);

	const FMatrix* OverriddenSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The overridden instance stays in its group"), OverriddenSlot);
	UTEST_EQUAL(TEXT("The override rewrites the slot in place"),
		UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FMassRenderISMInstanceFragment>().InstanceIndex, InstanceIndexBeforeOverride);
	UTEST_TRUE(TEXT("The slot holds the override"), OverriddenSlot->Equals(OverrideTransform.ToMatrixWithScale()));

	MeshComponent->ClearRenderTransformOverride();
	RunProcessor(Fixture, DirtyProcessor);

	const FMatrix* RestoredSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The restored instance stays in its group"), RestoredSlot);
	UTEST_TRUE(TEXT("Clearing the override writes the simulated pose back"), RestoredSlot->Equals(SimulatedTransform.ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// On the auto-ISM path an offset alone rides the live FTransformFragment: the slot composes it over the simulated pose,
// a simulated move under it is drawn with the offset still applied, and clearing it writes the simulated pose back.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderOffsetISMSlotTest, TEST_NAME_ROOT ".ISMSlotComposesOffsetOverSimulatedPose", WorldTestFlags)
bool FSceneGraphMassRenderOffsetISMSlotTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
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
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(/*bTwoSided*/false), 0);

	UMassProcessor* DirtyProcessor = CreateSignalProcessorByPath(*this, Fixture, DirtyInstanceProcessorClassPath);
	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!DirtyProcessor || !BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);
	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();
	UTEST_NOT_NULL(TEXT("The mesh batches into an ISM group"), FindInstanceSlotMatrix(Fixture, Child));

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform"), TransformComponent);
	// The node the mesh registered at world entry is placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	DrawAtOffsetPose(Handler, TransformComponent, SimulatedTransform);
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	RunProcessor(Fixture, DirtyProcessor);
	const FMatrix* OffsetSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The offset instance stays in its group"), OffsetSlot);
	UTEST_TRUE(TEXT("The slot composes the offset over the simulated pose"), OffsetSlot->Equals(OffsetPose(SimulatedTransform).ToMatrixWithScale()));

	const FTransform MovedSimulatedTransform(SimulatedTransform.GetRotation(), SimulatedTransform.GetLocation() + FVector(300.0, -200.0, 0.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MovedSimulatedTransform);
	UE::SceneGraphAPI::Mass::Signal(Child, UE::Mass::Signals::TransformChanged);
	RunProcessor(Fixture, DirtyProcessor);
	const FMatrix* MovedSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The moved instance stays in its group"), MovedSlot);
	UTEST_TRUE(TEXT("A simulated move under the offset is drawn with the offset still applied"), MovedSlot->Equals(OffsetPose(MovedSimulatedTransform).ToMatrixWithScale()));

	Handler.Drawn = nullptr;
	TransformComponent->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	RunProcessor(Fixture, DirtyProcessor);
	const FMatrix* RestoredSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The restored instance stays in its group"), RestoredSlot);
	UTEST_TRUE(TEXT("The render signal that ends the offset writes the simulated pose back"), RestoredSlot->Equals(MovedSimulatedTransform.ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// A transform that follows another is drawn away from where it is simulated when what it follows is, a child under a corrected parent.
// The render signal is raised on the transform at the head of the chain only, and reaches each follower's changed connector as a move does:
// the follower's mesh stages its own offset on it, at any depth, and takes it back on the signal that ends it.
// A move of what it follows, with nothing drawn away from where it is simulated, stages nothing.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderOffsetFollowerTest, TEST_NAME_ROOT ".FollowerStagesItsOffset", WorldTestFlags)
bool FSceneGraphMassRenderOffsetFollowerTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The mesh follows a transform that itself follows the head of the chain.
	verse::entity* Head = Fixture.CreateDetachedChild(*this);
	verse::entity* Middle = Fixture.CreateDetachedChild(*this);
	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!Head || !Middle || !MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the head of the chain outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Head }));
	UTEST_TRUE(TEXT("Adding the middle of the chain under its head succeeds"), Head->AddEntitiesNative({ Middle }));
	UTEST_TRUE(TEXT("Adding the mesh child under the middle of the chain succeeds"), Middle->AddEntitiesNative({ Child }));
	verse::transform_component* HeadTransform = Head->GetComponentByType<verse::transform_component>();
	verse::transform_component* ChildTransform = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The head of the chain has a transform"), HeadTransform);
	UTEST_NOT_NULL(TEXT("The mesh child has a transform"), ChildTransform);

	// The nodes registered at scene entry are placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	HeadTransform->SetLocalFTransform(FTransform(FVector(50.0, 0.0, 0.0)));
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	const FTransform SimulatedTransform = ChildTransform->GetGlobalFTransform();
	UTEST_TRUE(TEXT("The mesh child follows the head of the chain"), SimulatedTransform.GetLocation().Equals(FVector(50.0, 0.0, 0.0)));
	UTEST_NULL(TEXT("A move of what the mesh child follows stages no render-only pose")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>());

	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	DrawAtOffsetPose(Handler, ChildTransform, SimulatedTransform);
	HeadTransform->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	const FMassRenderTransformOverrideFragment* OffsetFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_NOT_NULL(TEXT("The mesh child stages its offset on the render signal of the head of its chain"), OffsetFragment);
	UTEST_TRUE(TEXT("The mesh child's fragment carries its offset"), OffsetFragment->bApplyOffset
		&& OffsetFragment->OffsetTranslation.Equals(OffsetTranslation) && OffsetFragment->OffsetRotation.Equals(OffsetRotation));

	Handler.Drawn = nullptr;
	HeadTransform->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	const FMassRenderTransformOverrideFragment* ClearedFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_TRUE(TEXT("The render signal that ends the offset clears the mesh child's"), ClearedFragment == nullptr || !ClearedFragment->bApplyOffset);
	return true;
}

//-----------------------------------------------------------------------------
// A mesh that enters the world while the movement handler draws its entity away from where it is simulated stages the offset as it enters.
// It does not wait for the next render signal of its transform.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderOffsetWorldEntryTest, TEST_NAME_ROOT ".WorldEntryStagesOffset", WorldTestFlags)
bool FSceneGraphMassRenderOffsetWorldEntryTest::RunTest(const FString& Parameters)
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
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform"), TransformComponent);
	const FTransform SimulatedTransform = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().GetTransform();

	// A disabled mesh stays in the scene but leaves the world, and its presentation fragments leave with it.
	MeshComponent->Disable();
	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	DrawAtOffsetPose(Handler, TransformComponent, SimulatedTransform);
	UTEST_NULL(TEXT("A mesh outside the world stages no render-only pose"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>());

	MeshComponent->Enable();
	const FMassRenderTransformOverrideFragment* OffsetFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderTransformOverrideFragment>();
	UTEST_NOT_NULL(TEXT("The mesh stages its offset as it enters the world, with no render signal raised"), OffsetFragment);
	UTEST_TRUE(TEXT("The fragment carries the offset"), OffsetFragment->bApplyOffset
		&& OffsetFragment->OffsetTranslation.Equals(OffsetTranslation) && OffsetFragment->OffsetRotation.Equals(OffsetRotation));
	return true;
}

//-----------------------------------------------------------------------------
// Mirroring is a property of the drawn matrix, so a mirrored override on a one-sided mesh re-keys the instance into the reverse-culled group
// although its simulated pose is not mirrored.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideMirrorTest, TEST_NAME_ROOT ".MirroredOverrideRekeysISMInstance", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideMirrorTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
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
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(/*bTwoSided*/false), 0);

	UMassProcessor* DirtyProcessor = CreateSignalProcessorByPath(*this, Fixture, DirtyInstanceProcessorClassPath);
	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!DirtyProcessor || !BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The unmirrored mesh batches into an ISM group"), FindInstanceSlotMatrix(Fixture, Child));

	const FTransform MirroredOverride(FQuat::Identity, FVector(250.0, 0.0, 0.0), FVector(-1.0, 1.0, 1.0));
	MeshComponent->SetRenderTransformOverride(MirroredOverride);
	RunProcessor(Fixture, DirtyProcessor);

	const FMassEntityView RekeyedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The simulated pose is not mirrored"), RekeyedView.GetFragmentData<FTransformFragment>().GetTransform().GetDeterminant() > 0.0);
	UTEST_NULL(TEXT("The mirrored override unlinks the instance from its unmirrored group"), RekeyedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	RunProcessor(Fixture, BatchingProcessor);
	const FMatrix* RebatchedSlot = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The mirrored override re-batches into the reverse-culled group"), RebatchedSlot);
	UTEST_TRUE(TEXT("The re-batched slot holds the override"), RebatchedSlot->Equals(MirroredOverride.ToMatrixWithScale()));
	return true;
}

//-----------------------------------------------------------------------------
// With Mass rendering off the proxy implementation presents the mesh, and it reads the override from the same component state.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideProxyTest, TEST_NAME_ROOT ".ProxyImplementationDrawsOverride", WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideProxyTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar DisableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, false};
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

	const FMeshEntityComponentImpl* ProxyImpl = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
	UTEST_NOT_NULL(TEXT("With Mass rendering off the mesh takes the proxy implementation"), ProxyImpl);
	FBoundedBox SimulatedBounds;
	MeshComponent->GetBoundedGlobalBox(SimulatedBounds);

	MeshComponent->SetRenderTransformOverride(OverrideTransform);
	UTEST_TRUE(TEXT("The proxy implementation draws the override"), ProxyImpl->GetRenderMatrix().Equals(OverrideTransform.ToMatrixWithScale()));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The proxy path stages no Mass fragment"), !View.IsValid() || View.GetFragmentDataPtr<FMassRenderTransformOverrideFragment>() == nullptr);

	FBoundedBox PosedBounds;
	MeshComponent->GetBoundedGlobalBox(PosedBounds);
	UTEST_TRUE(TEXT("The gameplay bounds keep the simulated pose on the proxy implementation"), FBoundedBox::ToFBox(PosedBounds).Equals(FBoundedBox::ToFBox(SimulatedBounds)));

	MeshComponent->ClearRenderTransformOverride();
	UTEST_TRUE(TEXT("The proxy implementation draws the simulated pose once cleared"), ProxyImpl->GetRenderMatrix().Equals(MeshComponent->GetTransform().ToMatrixWithScale()));
	return true;
}

} // namespace SceneGraphMassTests::RenderTransformOverride

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
