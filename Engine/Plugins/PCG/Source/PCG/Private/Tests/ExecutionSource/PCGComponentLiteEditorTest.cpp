// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGInputOutputSettings.h"
#include "PCGManagedResource.h"
#include "PCGNode.h"
#include "PCGSubsystem.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Tests/PCGTestsCommon.h"

#include "ComponentInstanceDataCache.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

#if WITH_EDITOR

/**
 * The Lite component in an isolated world with a real PCG subsystem: editor-only generation policy, explicit inputs, resources,
 * reconstruction, undo and invalidation. The world is never handed to the editor as its edited world; the tests drive the
 * subsystem themselves.
 */
namespace PCGComponentLiteEditorTest
{
	constexpr float TickDeltaSeconds = 1.0f / 60.0f;
	constexpr int32 MaxTicks = 10000;
	const FVector BoundsExtent(500.0);

	/** One Lite component on one actor in a world of the requested type, torn down with the case. */
	struct FHarness
	{
		explicit FHarness(EWorldType::Type InWorldType = EWorldType::Editor, bool bCreatedByConstructionScript = false)
		{
			UWorld::InitializationValues WorldInitialization;
			WorldInitialization.CreateNavigation(false).CreateAISystem(false);

			const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("PCGComponentLiteTestWorld"));
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(InWorldType);
			World = UWorld::CreateWorld(InWorldType, /*bInformEngineOfWorld=*/false, WorldName, GetTransientPackage(), /*bAddToRoot=*/true, SP_NumPlatforms, &WorldInitialization);
			check(World);
			WorldContext.SetCurrentWorld(World);

			FActorSpawnParameters SpawnParams;
			SpawnParams.ObjectFlags = RF_Transient;
			Actor = World->SpawnActor<AActor>(SpawnParams);

			// Registration reads the actor bounds: the root exists before the component.
			UBoxComponent* Bounds = NewObject<UBoxComponent>(Actor, TEXT("Bounds"), RF_Transient);
			Bounds->SetBoxExtent(BoundsExtent);
			Bounds->SetMobility(EComponentMobility::Static);
			Bounds->RegisterComponent();
			Actor->AddInstanceComponent(Bounds);
			Actor->SetRootComponent(Bounds);

			Lite = AddLiteComponent(bCreatedByConstructionScript);

			Subsystem = UPCGSubsystem::GetInstance(World);
			check(Subsystem);
			GenerationDoneHandle = Subsystem->GetOnPCGSourceGenerationDone().AddLambda([this](IPCGBaseSubsystem*, IPCGGraphExecutionSource*, EPCGGenerationStatus InStatus)
			{
				GenerationStatuses.Add(InStatus);
			});
		}

		~FHarness()
		{
			Subsystem->GetOnPCGSourceGenerationDone().Remove(GenerationDoneHandle);

			GEngine->ShutdownWorldNetDriver(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/true);
			GEngine->DestroyWorldContext(World);
			World->RemoveFromRoot();
		}

		/**
		 * Adds a registered Lite component named like the one a construction script would recreate. A component added in the Blueprint
		 * editor comes from the simple construction script; the engine snapshots the properties of those only.
		 */
		UPCGComponentLite* AddLiteComponent(bool bCreatedByConstructionScript)
		{
			UPCGComponentLite* Component = NewObject<UPCGComponentLite>(Actor, TEXT("PCGLite"), RF_Transient);
			if (bCreatedByConstructionScript)
			{
				Component->CreationMethod = EComponentCreationMethod::SimpleConstructionScript;
			}
			else
			{
				Actor->AddInstanceComponent(Component);
			}

			Component->RegisterComponent();
			return Component;
		}

		/** Graph producing one point at the actor origin. */
		static UPCGGraph* MakePointsGraph()
		{
			UPCGGraph* Graph = NewObject<UPCGGraph>();
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform::Identity });
			Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
			return Graph;
		}

		/** Graph spawning one cube instance on the point, so that a managed component lands on the owner actor. */
		static UPCGGraph* MakeMeshGraph()
		{
			UPCGGraph* Graph = NewObject<UPCGGraph>();
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform::Identity });

			UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
			UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
			FPCGMeshSelectorWeightedStruct& MeshSelector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
			FPCGMeshSelectorWeightedStructEntry& MeshEntry = MeshSelector.MeshEntries.Emplace_GetRef();
			MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
			MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

			Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
			return Graph;
		}

		/** Assigns the graph and absorbs the refresh the assignment schedules, so that the case starts idle. */
		void AssignGraph(UPCGGraph* InGraph)
		{
			Lite->SetGraphInterface(InGraph);
			TickUntilIdle();
		}

		bool IsIdle() const
		{
			return !Subsystem->IsAnyGraphCurrentlyExecuting() && !Lite->IsGenerating() && !Lite->IsCleaningUp() && !Lite->IsRefreshInProgress();
		}

		/** Drives the subsystem, and the core ticker carrying the executor's deferred game-thread work, until nothing is left. */
		bool TickUntilIdle()
		{
			for (int32 Tick = 0; Tick < MaxTicks; ++Tick)
			{
				Subsystem->Tick(TickDeltaSeconds);
				FTSTicker::GetCoreTicker().Tick(TickDeltaSeconds);

				if (IsIdle())
				{
					return true;
				}
			}

			return false;
		}

		FPCGTaskId Generate(bool bForce = false)
		{
			IPCGGraphExecutionState::FGenerateParams Params;
			Params.bEvenIfAlreadyGenerated = bForce;
			return Lite->GetExecutionState().Generate(Params);
		}

		FPCGTaskId Cleanup(bool bReleaseManagedResources = true)
		{
			IPCGGraphExecutionState::FCleanupParams Params;
			Params.bReleaseManagedResources = bReleaseManagedResources;
			return Lite->GetExecutionState().Cleanup(Params);
		}

		/** The single retained output, null when there is none or more than one. */
		const UPCGData* GetRetainedOutput() const
		{
			const FPCGDataCollection& Output = Lite->GetGeneratedGraphOutput();
			return Output.TaggedData.Num() == 1 ? Output.TaggedData[0].Data.Get() : nullptr;
		}

		UWorld* World = nullptr;
		AActor* Actor = nullptr;
		UPCGComponentLite* Lite = nullptr;
		UPCGSubsystem* Subsystem = nullptr;
		FDelegateHandle GenerationDoneHandle;
		TArray<EPCGGenerationStatus> GenerationStatuses;
	};

	int32 CountManagedResources(const UPCGComponentBase* InComponent)
	{
		int32 Count = 0;
		InComponent->ForEachConstManagedResource([&Count](const UPCGManagedResource*) { ++Count; });
		return Count;
	}

	template <typename T>
	T* FindManagedResource(UPCGComponentBase* InComponent)
	{
		T* Found = nullptr;
		InComponent->ForEachManagedResource([&Found](UPCGManagedResource* Resource)
		{
			if (!Found)
			{
				Found = Cast<T>(Resource);
			}
		});

		return Found;
	}

	/** The instanced static mesh component the cube graph spawned on the owner actor, null when there is none. */
	UInstancedStaticMeshComponent* FindSpawnedMeshComponent(UPCGComponentBase* InComponent)
	{
		UPCGManagedISMComponent* Resource = FindManagedResource<UPCGManagedISMComponent>(InComponent);
		return Resource ? Resource->GetComponent() : nullptr;
	}
}

class FPCGComponentLiteEditorTest : public FPCGTestBaseClass
{
public:
	using FPCGTestBaseClass::FPCGTestBaseClass;

	/** The component under test must stay quiet; a case expecting a warning registers it. */
	virtual bool ElevateLogWarningsToErrors() override { return true; }

protected:
	bool TestGenerationStatuses(const TCHAR* What, const PCGComponentLiteEditorTest::FHarness& Harness, std::initializer_list<EPCGGenerationStatus> InExpected)
	{
		const TArray<EPCGGenerationStatus> Expected(InExpected);
		return TestTrue(What, Harness.GenerationStatuses == Expected);
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteGenerateTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.Generate", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteGenerateTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	Harness.AssignGraph(FHarness::MakeMeshGraph());

	UTEST_TRUE("Editor world supports generation", Lite->IsGenerationSupported());
	UTEST_TRUE("Nothing generated by the assignment", Harness.GenerationStatuses.IsEmpty());

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generating", Lite->IsGenerating());
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());

	UTEST_TRUE("Generated", Lite->GetExecutionState().IsGenerated());
	UTEST_FALSE("Fresh content is not stale", Lite->bDirtyGenerated);
	UTEST_TRUE("Generated bounds are the actor bounds", Lite->GetExecutionState().GetGeneratedBounds().Equals(FBox(-BoundsExtent, BoundsExtent)));
	TestGenerationStatuses(TEXT("One completed generation"), Harness, { EPCGGenerationStatus::Completed });

	// The output is retained by the component.
	const UPCGData* Output = Harness.GetRetainedOutput();
	UTEST_NOT_NULL("Retained output", Output);
	UTEST_TRUE("Retained output is owned by the component", Output->GetOuter() == Lite);

	// The spawner put its instances on the owner actor, through a resource the component manages.
	UTEST_EQUAL("Managed resources", CountManagedResources(Lite), 1);
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);
	UTEST_TRUE("Mesh component is on the owner actor", MeshComponent->GetOwner() == Harness.Actor);
	UTEST_EQUAL("Instances", MeshComponent->GetInstanceCount(), 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteRegenerateCleanupCancelTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.RegenerateCleanupCancel", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteRegenerateCleanupCancelTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	Harness.AssignGraph(FHarness::MakeMeshGraph());

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);
	const UPCGData* FirstOutput = Harness.GetRetainedOutput();
	UTEST_NOT_NULL("First output", FirstOutput);

	// Fresh content refuses a plain request; a forced one regenerates and reuses the mesh component.
	UTEST_TRUE("Plain request refused", Harness.Generate() == InvalidPCGTaskId);
	UTEST_TRUE("Forced request accepted", Harness.Generate(/*bForce=*/true) != InvalidPCGTaskId);
	UTEST_TRUE("Regeneration completed", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Two completed generations"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
	UTEST_TRUE("Mesh component reused", IsValid(MeshComponent) && FindSpawnedMeshComponent(Lite) == MeshComponent);
	UTEST_EQUAL("Instances after regeneration", MeshComponent->GetInstanceCount(), 1);
	UTEST_TRUE("Output replaced", Harness.GetRetainedOutput() != nullptr && Harness.GetRetainedOutput() != FirstOutput);
	UTEST_TRUE("Previous output released", FirstOutput->GetOuter() == GetTransientPackage());

	// Cleanup releases the mesh component with the output.
	UTEST_TRUE("Cleanup accepted", Harness.Cleanup() != InvalidPCGTaskId);
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_FALSE("Not generated after cleanup", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Output released", Lite->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	UTEST_EQUAL("No managed resource left", CountManagedResources(Lite), 0);
	UTEST_FALSE("Mesh component destroyed", IsValid(MeshComponent));

	// A cancelled generation leaves nothing behind and the component recovers.
	UTEST_TRUE("Generation accepted again", Harness.Generate() != InvalidPCGTaskId);
	Lite->CancelGeneration();
	UTEST_FALSE("Not generating after cancel", Lite->IsGenerating());
	UTEST_FALSE("Not generated after cancel", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Idle after cancel", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Cancel aborted"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed, EPCGGenerationStatus::Aborted });

	UTEST_TRUE("Generation accepted after cancel", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed after cancel", Harness.TickUntilIdle());
	UTEST_TRUE("Generated after cancel", Lite->GetExecutionState().IsGenerated());
	UTEST_NOT_NULL("Mesh component spawned again", FindSpawnedMeshComponent(Lite));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteGameWorldRefusedTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.GameWorldRefused", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteGameWorldRefusedTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness(EWorldType::Game);
	UPCGComponentLite* Lite = Harness.Lite;
	Harness.AssignGraph(FHarness::MakePointsGraph());

	UTEST_FALSE("Game world does not support generation", Lite->IsGenerationSupported());
	UTEST_TRUE("Forced request refused", Harness.Generate(/*bForce=*/true) == InvalidPCGTaskId);
	UTEST_FALSE("Not generating", Lite->IsGenerating());
	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	UTEST_FALSE("Not generated", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Nothing ran", Harness.GenerationStatuses.IsEmpty());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteImplicitInputsDiagnosedTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.ImplicitInputsDiagnosed", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteImplicitInputsDiagnosedTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;

	// The graph reads the default input pin the legacy component would feed with its actor data.
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	Graph->AddEdge(Graph->GetInputNode(), PCGPinConstants::DefaultInputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	const bool bHadDefaultConstructedInputs = Graph->HasDefaultConstructedInputs();
	Harness.AssignGraph(Graph);

	AddExpectedMessage(TEXT("reads the implicit input pins (In)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/1, /*IsRegex=*/false);

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UTEST_TRUE("Generated", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("No implicit data reached the output", Lite->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	UTEST_EQUAL("Shared graph flag untouched", Graph->HasDefaultConstructedInputs(), bHadDefaultConstructedInputs);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteHierarchicalGenerationRefusedTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.HierarchicalGenerationRefused", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteHierarchicalGenerationRefusedTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;

	// Hierarchical generation has no public setter: flip the reflected property, as the details panel does.
	UPCGGraph* Graph = FHarness::MakePointsGraph();
	FBoolProperty* HierarchicalGenerationProperty = CastField<FBoolProperty>(UPCGGraph::StaticClass()->FindPropertyByName(TEXT("bUseHierarchicalGeneration")));
	UTEST_NOT_NULL("Hierarchical generation property", HierarchicalGenerationProperty);
	HierarchicalGenerationProperty->SetPropertyValue_InContainer(Graph, true);
	UTEST_TRUE("Hierarchical generation enabled", Graph->IsHierarchicalGenerationEnabled());
	Harness.AssignGraph(Graph);

	AddExpectedMessage(TEXT("uses hierarchical generation"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/1, /*IsRegex=*/false);

	UTEST_TRUE("Request refused", Harness.Generate(/*bForce=*/true) == InvalidPCGTaskId);
	UTEST_FALSE("Not generating", Lite->IsGenerating());
	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	UTEST_TRUE("Nothing ran", Harness.GenerationStatuses.IsEmpty());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteReconstructionTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.Reconstruction", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteReconstructionTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness(EWorldType::Editor, /*bCreatedByConstructionScript=*/true);
	UPCGComponentLite* Replaced = Harness.Lite;
	UPCGGraph* Graph = FHarness::MakeMeshGraph();
	Harness.AssignGraph(Graph);

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Replaced);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);
	const FBox GeneratedBounds = Replaced->GetExecutionState().GetGeneratedBounds();

	// Mirrors AActor::RerunConstructionScripts: snapshot, destroy, recreate under the same name, apply.
	UPCGComponentLite* Replacement = nullptr;
	{
		TGuardValue<bool> ReconstructionGuard(GIsReconstructingBlueprintInstances, true);
		FComponentInstanceDataCache InstanceDataCache(Harness.Actor);

		Harness.Actor->DestroyConstructedComponents();
		Replacement = Harness.AddLiteComponent(/*bCreatedByConstructionScript=*/true);
		Replacement->SetGraphInterface(Graph);

		InstanceDataCache.ApplyToActor(Harness.Actor, ECacheApplyPhase::PostUserConstructionScript);
	}
	Harness.Lite = Replacement;

	UTEST_TRUE("Mesh component survived the replacement", IsValid(MeshComponent));
	UTEST_TRUE("Replacement is generated", Replacement->GetExecutionState().IsGenerated());
	UTEST_TRUE("Generated bounds travel", Replacement->GetExecutionState().GetGeneratedBounds().Equals(GeneratedBounds));
	UTEST_EQUAL("Resources duplicated", CountManagedResources(Replacement), 1);
	UPCGManagedISMComponent* DuplicatedResource = FindManagedResource<UPCGManagedISMComponent>(Replacement);
	UTEST_NOT_NULL("Duplicated resource", DuplicatedResource);
	UTEST_TRUE("Duplicated resource is owned by the replacement", DuplicatedResource->GetOuter() == Replacement);
	UTEST_TRUE("Duplicated resource points at the surviving mesh component", DuplicatedResource->GetComponent() == MeshComponent);
	UTEST_TRUE("Refresh pending", Replacement->IsRefreshInProgress());

	// The refresh finds fresh content and regenerates nothing; the subsystem now knows the replacement only.
	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Nothing regenerated"), Harness, { EPCGGenerationStatus::Completed });
	const TSet<IPCGGraphExecutionSource*> RegisteredSources = Harness.Subsystem->GetAllRegisteredExecutionSources();
	UTEST_TRUE("Replacement registered", RegisteredSources.Contains(Replacement));
	UTEST_FALSE("Replaced instance unregistered", RegisteredSources.Contains(Replaced));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteUndoTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.Undo", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteUndoTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	Harness.AssignGraph(FHarness::MakeMeshGraph());

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);

	// Stands in for the transaction buffer: whatever it restored is stale and a forced refresh follows.
	Lite->PreEditUndo();
	Lite->PostEditUndo();
	UTEST_TRUE("Stale after undo", Lite->bDirtyGenerated);
	UTEST_TRUE("Refresh pending", Lite->IsRefreshInProgress());

	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Regenerated once"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
	UTEST_FALSE("Fresh after the refresh", Lite->bDirtyGenerated);
	UTEST_TRUE("Mesh component reused", IsValid(MeshComponent) && FindSpawnedMeshComponent(Lite) == MeshComponent);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteEditorInvalidationTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.EditorInvalidation", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteEditorInvalidationTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	Harness.AssignGraph(FHarness::MakeMeshGraph());

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);

	// A seed change through the property editor dirties and refreshes; the regeneration reuses the mesh component.
	Lite->Seed = 7;
	FPropertyChangedEvent SeedChangedEvent(UPCGComponentBase::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UPCGComponentBase, Seed)));
	Lite->PostEditChangeProperty(SeedChangedEvent);
	UTEST_TRUE("Stale after the seed change", Lite->bDirtyGenerated);
	UTEST_TRUE("Refresh pending", Lite->IsRefreshInProgress());

	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Regenerated once"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
	UTEST_FALSE("Fresh after the refresh", Lite->bDirtyGenerated);
	UTEST_TRUE("Mesh component reused", IsValid(MeshComponent) && FindSpawnedMeshComponent(Lite) == MeshComponent);

	// Losing the graph cleans up, the mesh component with it.
	Lite->SetGraphInterface(nullptr);
	UTEST_TRUE("Cleanup scheduled", Lite->IsCleaningUp());
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_FALSE("Not generated", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Output released", Lite->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	UTEST_EQUAL("No managed resource left", CountManagedResources(Lite), 0);
	UTEST_FALSE("Mesh component destroyed", IsValid(MeshComponent));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteSaveLoadAndDuplicateTest, FPCGComponentLiteEditorTest, "Plugins.PCG.ComponentLite.SaveLoadAndDuplicate", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteSaveLoadAndDuplicateTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	UPCGGraph* Graph = FHarness::MakePointsGraph();
	Lite->Seed = 13;
	Harness.AssignGraph(Graph);

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const UPCGData* Output = Harness.GetRetainedOutput();
	UTEST_NOT_NULL("Retained output", Output);

	// Serialization round trip, as a save and reload would do. A memory reader has to be handed the writer's custom versions.
	TArray<uint8> Bytes;
	FObjectWriter Writer(Lite, Bytes);

	UPCGComponentLite* Loaded = NewObject<UPCGComponentLite>(Harness.Actor, TEXT("PCGLiteLoaded"), RF_Transient);
	FObjectReader Reader(Bytes);
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Loaded->Serialize(Reader);

	UTEST_TRUE("Loaded component is generated", Loaded->GetExecutionState().IsGenerated());
	UTEST_TRUE("Loaded graph", Loaded->GetGraph() == Graph);
	UTEST_EQUAL("Loaded seed", Loaded->Seed, 13);
	UTEST_EQUAL("Loaded output count", Loaded->GetGeneratedGraphOutput().TaggedData.Num(), 1);
	UTEST_TRUE("Loaded output references the saved data", Loaded->GetGeneratedGraphOutput().TaggedData[0].Data == Output);

	// Duplication, as copy/paste would do: the copy owns its own output.
	UPCGComponentLite* Copy = DuplicateObject<UPCGComponentLite>(Lite, Harness.Actor, TEXT("PCGLiteCopy"));
	UTEST_TRUE("Copy is generated", Copy->GetExecutionState().IsGenerated());
	UTEST_TRUE("Copy graph", Copy->GetGraph() == Graph);
	UTEST_EQUAL("Copy seed", Copy->Seed, 13);
	UTEST_EQUAL("Copy output count", Copy->GetGeneratedGraphOutput().TaggedData.Num(), 1);
	const UPCGData* CopyOutput = Copy->GetGeneratedGraphOutput().TaggedData[0].Data;
	UTEST_NOT_NULL("Copy output", CopyOutput);
	UTEST_TRUE("Copy output is a duplicate", CopyOutput != Output);
	UTEST_TRUE("Copy output is owned by the copy", CopyOutput->GetOuter() == Copy);

	return true;
}

#endif // WITH_EDITOR
