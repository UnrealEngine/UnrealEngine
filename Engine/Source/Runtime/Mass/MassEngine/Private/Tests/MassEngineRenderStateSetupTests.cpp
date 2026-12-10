// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Mass/ProcessingTypes.h"
#include "MassEngineTypes.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Materials/Material.h"
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineRenderISMProcessors.h"
#include "Mesh/MassEngineRenderStateProcessors.h"
#include "Mesh/MassISMRenderStateHelper.h"
#include "Mesh/MassRenderStateTeardown.h"
#include "Misc/NotNull.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateSetupWorldModesTest, "System.Engine.Mass.MassEngine.RenderState.SetupSkipsADedicatedServerWorld"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateSetupWorldModesTest::RunTest(const FString& Parameters)
{
	// The flags are those UE::Mass::Utils::GetProcessorExecutionFlagsForWorld answers for each kind of world.
	const TNotNull<const UMassSetupRenderStateProcessor*> SetupProcessor = GetDefault<UMassSetupRenderStateProcessor>();

	TestFalse(TEXT("A dedicated server world does not run the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A listen server world runs the setup pass")
		, SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A client world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Client));
	TestTrue(TEXT("A standalone world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::Standalone));
	TestTrue(TEXT("An editor world runs the setup pass"), SetupProcessor->ShouldExecute(SetupProcessor, EProcessorExecutionFlags::EditorWorld));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineAutoISMWorldModesTest, "System.Engine.Mass.MassEngine.RenderState.AutoISMSkipsADedicatedServerWorld"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineAutoISMWorldModesTest::RunTest(const FString& Parameters)
{
	// The flags are those UE::Mass::Utils::GetProcessorExecutionFlagsForWorld answers for each kind of world.
	const TNotNull<const UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor*> InstantiateProcessor = GetDefault<UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor>();
	TestFalse(TEXT("A dedicated server world does not run the auto-ISM setup pass"), InstantiateProcessor->ShouldExecute(InstantiateProcessor, EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A listen server world runs the auto-ISM setup pass")
		, InstantiateProcessor->ShouldExecute(InstantiateProcessor, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A client world runs the auto-ISM setup pass"), InstantiateProcessor->ShouldExecute(InstantiateProcessor, EProcessorExecutionFlags::Client));
	TestTrue(TEXT("A standalone world runs the auto-ISM setup pass"), InstantiateProcessor->ShouldExecute(InstantiateProcessor, EProcessorExecutionFlags::Standalone));
	TestTrue(TEXT("An editor world runs the auto-ISM setup pass"), InstantiateProcessor->ShouldExecute(InstantiateProcessor, EProcessorExecutionFlags::EditorWorld));

	const TNotNull<const UMassDirtyRenderISMInstanceProcessor*> DirtyProcessor = GetDefault<UMassDirtyRenderISMInstanceProcessor>();
	TestFalse(TEXT("A dedicated server world does not run the auto-ISM dirty-instance pass"), DirtyProcessor->ShouldExecute(DirtyProcessor, EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A listen server world runs the auto-ISM dirty-instance pass")
		, DirtyProcessor->ShouldExecute(DirtyProcessor, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A client world runs the auto-ISM dirty-instance pass"), DirtyProcessor->ShouldExecute(DirtyProcessor, EProcessorExecutionFlags::Client));
	TestTrue(TEXT("A standalone world runs the auto-ISM dirty-instance pass"), DirtyProcessor->ShouldExecute(DirtyProcessor, EProcessorExecutionFlags::Standalone));
	TestTrue(TEXT("An editor world runs the auto-ISM dirty-instance pass"), DirtyProcessor->ShouldExecute(DirtyProcessor, EProcessorExecutionFlags::EditorWorld));

	// The destroy observer stays active in all world modes to match MassEngine's observer cleanup contract.
	const TNotNull<const UMassISMDestroyRenderStateProcessor*> DestroyProcessor = GetDefault<UMassISMDestroyRenderStateProcessor>();
	TestTrue(TEXT("A dedicated server world keeps the auto-ISM destroy observer"), DestroyProcessor->ShouldExecute(DestroyProcessor, EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A listen server world keeps the auto-ISM destroy observer")
		, DestroyProcessor->ShouldExecute(DestroyProcessor, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
	TestTrue(TEXT("A client world keeps the auto-ISM destroy observer"), DestroyProcessor->ShouldExecute(DestroyProcessor, EProcessorExecutionFlags::Client));
	TestTrue(TEXT("A standalone world keeps the auto-ISM destroy observer"), DestroyProcessor->ShouldExecute(DestroyProcessor, EProcessorExecutionFlags::Standalone));
	TestTrue(TEXT("An editor world keeps the auto-ISM destroy observer"), DestroyProcessor->ShouldExecute(DestroyProcessor, EProcessorExecutionFlags::EditorWorld));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineDirtyISMInstanceScenelessWorldTest, "System.Engine.Mass.MassEngine.RenderState.DirtyISMInstanceSkipsUpdateInstancesWithoutAScene"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMassEngineDirtyISMInstanceScenelessWorldTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UTEST_NOT_NULL(TEXT("The engine cube mesh"), Mesh);

	// Override every slot on the cube mesh with a material carrying MATUSAGE_InstancedStaticMeshes.
	const TStrongObjectPtr<UMaterial> ISMMaterial(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	ISMMaterial->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);

	FWorldInitializationValues InitValues;
	InitValues.InitializeScenes(false)
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.CreateFXSystem(false)
		.SetTransactional(false);

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/false, "MassEngineScenelessISMTestWorld"
		, /*InWorldPackage*/nullptr, /*bAddToRoot*/false, SP_NumPlatforms, &InitValues);
	UTEST_NOT_NULL(TEXT("Sceneless test world"), World);
	if (GEngine != nullptr)
	{
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(/*bInformEngineOfWorld*/false);
		if (GEngine != nullptr)
		{
			GEngine->DestroyWorldContext(World);
		}
	};
	UTEST_NULL(TEXT("Sceneless test world has no FScene"), World->Scene);

	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	UTEST_NOT_NULL(TEXT("Mass entity subsystem"), EntitySubsystem);
	UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("Mass signal subsystem"), SignalSubsystem);

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	// Registered after DestroyWorld so render-state helpers are cleared before null-scene world teardown.
	ON_SCOPE_EXIT
	{
		UE::MassEngine::Mesh::DestroyAllRenderStateEntities(EntityManager);
	};

	FMassElementBitSet Composition;
	Composition.Add<FTransformFragment>();
	Composition.Add<FMassRenderISMCandidateTag>();
	Composition.Add<FMassStaticMeshFragment>();
	Composition.Add<FMassVisualizationMeshFragment>();
	Composition.Add<FMassOverrideMaterialsFragment>();
	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(Composition);

	FMassOverrideMaterialsFragment OverrideMaterials;
	OverrideMaterials.OverrideMaterials.Init(ISMMaterial.Get(), Mesh->GetStaticMaterials().Num());

	FMassArchetypeSharedFragmentValues SharedValues;
	SharedValues.Add(EntityManager.GetOrCreateConstSharedFragment(FMassStaticMeshFragment(Mesh)));
	SharedValues.Add(EntityManager.GetOrCreateConstSharedFragment(FMassVisualizationMeshFragment()));
	SharedValues.Add(EntityManager.GetOrCreateConstSharedFragment(OverrideMaterials));
	SharedValues.Sort();

	TArray<FMassEntityHandle> CreatedEntities;
	EntityManager.BatchCreateEntities(Archetype, SharedValues, /*Count*/1, CreatedEntities);
	UTEST_EQUAL(TEXT("Created one ISM candidate entity"), CreatedEntities.Num(), 1);
	const FMassEntityHandle InstanceEntity = CreatedEntities[0];

	const FTransform InitialTransform(FVector(100.0, 200.0, 300.0));
	EntityManager.GetFragmentDataChecked<FTransformFragment>(InstanceEntity).SetTransform(InitialTransform);

	UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor* InstantiateProcessor = NewObject<UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor>(World);
	InstantiateProcessor->CallInitialize(World, EntityManager.AsShared());
	{
		UE::Mass::FProcessingContext ProcessingContext(EntityManager, /*InDeltaSeconds*/0.0f);
		UE::Mass::Executor::Run(*InstantiateProcessor, ProcessingContext);
	}

	const FMassEntityView InstanceView(EntityManager, InstanceEntity);
	const FMassRenderISMLinkFragment* LinkFragment = InstanceView.GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	UTEST_NOT_NULL(TEXT("Instance entity is linked to an auto-ISM group"), LinkFragment);
	const FMassRenderISMInstanceFragment* InstanceFragment = InstanceView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("Instance entity received an ISM slot"), InstanceFragment);

	const FMassEntityHandle GroupEntity = LinkFragment->LinkedEntityHandle;
	UTEST_TRUE(TEXT("Auto-ISM group entity is valid"), EntityManager.IsEntityValid(GroupEntity));

	const FMassEntityView GroupView(EntityManager, GroupEntity);
	const FMassISMRenderStateHelper& GroupHelper = GroupView.GetFragmentData<FMassPrimitiveRenderStateFragment>().GetRenderStateHelper<FMassISMRenderStateHelper>();
	UTEST_FALSE(TEXT("Sceneless group has no created render state"), GroupHelper.IsRenderStateCreated());

	UMassDirtyRenderISMInstanceProcessor* DirtyProcessor = NewObject<UMassDirtyRenderISMInstanceProcessor>(World);
	DirtyProcessor->CallInitialize(World, EntityManager.AsShared());

	const FTransform UpdatedTransform(FVector(1500.0, -750.0, 420.0));
	EntityManager.GetFragmentDataChecked<FTransformFragment>(InstanceEntity).SetTransform(UpdatedTransform);
	SignalSubsystem->SignalEntity(UE::Mass::Signals::TransformChanged, InstanceEntity);
	{
		UE::Mass::FProcessingContext ProcessingContext(EntityManager, /*InDeltaSeconds*/0.0f);
		UE::Mass::Executor::Run(*DirtyProcessor, ProcessingContext);
	}

	UTEST_TRUE(TEXT("Auto-ISM group entity remains valid after dirty pass"), EntityManager.IsEntityValid(GroupEntity));

	const FMassEntityView PostRunInstanceView(EntityManager, InstanceEntity);
	const FMassRenderISMInstanceFragment* PostRunInstanceFragment = PostRunInstanceView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("Instance entity retains its ISM slot after dirty pass"), PostRunInstanceFragment);

	const FMassEntityView PostRunGroupView(EntityManager, GroupEntity);
	const FMassISMRenderStateHelper& PostRunGroupHelper = PostRunGroupView.GetFragmentData<FMassPrimitiveRenderStateFragment>().GetRenderStateHelper<FMassISMRenderStateHelper>();
	UTEST_FALSE(TEXT("Sceneless group still has no created render state"), PostRunGroupHelper.IsRenderStateCreated());

	const FMassRenderISMFragment& RenderISMFragment = PostRunGroupView.GetFragmentData<FMassRenderISMFragment>();
	UTEST_TRUE(TEXT("Instance slot index remains valid"), RenderISMFragment.PerInstanceSMData.IsValidIndex(PostRunInstanceFragment->InstanceIndex));
	const FMatrix ExpectedMatrix = UpdatedTransform.ToMatrixWithScale();
	UTEST_TRUE(TEXT("CPU instance matrix updated to the new transform")
		, RenderISMFragment.PerInstanceSMData[PostRunInstanceFragment->InstanceIndex].Transform.Equals(ExpectedMatrix));

	const FBoxSphereBounds ExpectedBounds(Mesh->GetBounds().GetBox().TransformBy(ExpectedMatrix));
	const FMassRenderPrimitiveFragment& RenderPrimitiveFragment = PostRunGroupView.GetFragmentData<FMassRenderPrimitiveFragment>();
	UTEST_TRUE(TEXT("Group local bounds refreshed without a scene"), RenderPrimitiveFragment.LocalBounds == ExpectedBounds);
	UTEST_TRUE(TEXT("Group world bounds refreshed without a scene"), RenderPrimitiveFragment.WorldBounds == ExpectedBounds);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
