// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSubsystem.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "StaticMeshCompiler.h"
#include "Components/ActorComponent.h"
#include "Containers/Ticker.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#if WITH_EDITOR

/** The GPU static mesh spawner producing procedural ISM components for a Lite component, and the render-state tracking that refreshes it. */
namespace PCGProceduralISMComponentLiteGPUTest
{
	using namespace PCGComponentTestCommon;

	constexpr int32 NumInstances = 3;
	const FString CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");

	/** Graph spawning one cube instance per point on the GPU. */
	UPCGGraph* MakeGPUMeshGraph()
	{
		TArray<FTransform> Transforms;
		for (int32 Index = 0; Index < NumInstances; ++Index)
		{
			Transforms.Emplace(FVector(100.0 * Index, 0.0, 0.0));
		}

		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, Transforms);

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		FPCGMeshSelectorWeightedStruct& MeshSelector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
		FPCGMeshSelectorWeightedStructEntry& MeshEntry = MeshSelector.MeshEntries.Emplace_GetRef();
		MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
		MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(CubePath));
		SpawnerSettings->bSynchronousLoad = true;
		SpawnerSettings->bApplyMeshBoundsToPoints = false;
		SpawnerSettings->SetExecuteOnGPU(true);

		Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}

	/** Forces the mesh spawner to create procedural ISM components, since the project may default to component-less primitives. Restored on destruction. */
	struct FScopedComponentPrimitives
	{
		FScopedComponentPrimitives()
			: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives")))
		{
			if (ensureMsgf(CVar, TEXT("Console variable not found, the test would silently run in the default mode.")))
			{
				RestoreValue = CVar->GetString();
				CVar->Set(0, ECVF_SetByConsole);
			}
		}

		~FScopedComponentPrimitives()
		{
			if (CVar)
			{
				CVar->Set(*RestoreValue, ECVF_SetByConsole);
			}
		}

		IConsoleVariable* CVar = nullptr;
		FString RestoreValue;
	};

	/** Drives the subsystem until idle while pumping the scene and the render thread, which the GPU work needs and no real frame provides here. */
	bool TickUntilIdleWithRendering(FWorldHarness& Harness)
	{
		for (int32 Tick = 0; Tick < FWorldHarness::MaxTicks; ++Tick)
		{
			Harness.Subsystem->Tick(FWorldHarness::TickDeltaSeconds);
			FTSTicker::GetCoreTicker().Tick(FWorldHarness::TickDeltaSeconds);

			Harness.World->SendAllEndOfFrameUpdates();
			if (Harness.World->Scene)
			{
				UpdateAllPrimitiveSceneInfosForScenes({ Harness.World->Scene });
			}

			FlushRenderingCommands();

			if (Harness.IsIdle())
			{
				return true;
			}
		}

		return false;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGProceduralISMComponentLiteGPUTest, PCGComponentTestCommon::FComponentAutomationTest, "Plugins.PCG.Compute.ProceduralISM.LiteComponent", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGProceduralISMComponentLiteGPUTest::RunTest(const FString& Parameters)
{
	using namespace PCGProceduralISMComponentLiteGPUTest;
	const FScopedComponentPrimitives ComponentPrimitives;

	// The GPU spawner defers its kernel until the mesh is loaded and compiled, and nothing pumps that here: make the mesh ready up front.
	const TStrongObjectPtr<UStaticMesh> Cube(LoadObject<UStaticMesh>(nullptr, *CubePath));
	UTEST_TRUE("Cube loaded", Cube.IsValid());
	FStaticMeshCompilingManager::Get().FinishCompilation({ Cube.Get() });

	FWorldHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActor());
	Harness.AssignGraph(Lite, MakeGPUMeshGraph());

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", TickUntilIdleWithRendering(Harness));
	UTEST_TRUE("Lite generated", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Lite records its procedural instances", Lite->AreProceduralInstancesInUse());

	UPCGManagedProceduralISMComponent* Resource = FindManagedResource<UPCGManagedProceduralISMComponent>(Lite);
	UTEST_NOT_NULL("Procedural ISM resource registered on the Lite component", Resource);
	UTEST_TRUE("Resource owned by the Lite component", Resource->GetOuter() == Lite);

	UPCGProceduralISMComponent* ProceduralMesh = Resource->GetComponent();
	UTEST_NOT_NULL("Procedural ISM component created", ProceduralMesh);
	UTEST_TRUE("Procedural ISM component on the owner actor", ProceduralMesh->GetOwner() == Lite->GetOwner());
	UTEST_EQUAL("One instance per point", ProceduralMesh->GetNumInstances(), NumInstances);
	UTEST_TRUE("Procedural ISM component tagged with the source", ProceduralMesh->ComponentTags.Contains(Lite->GetFName()));

	// The instance data lives in the GPU scene only: a dirtied render state refreshes the component managing the primitive, so that it is re-uploaded.
	const int32 NumGenerations = Harness.GenerationStatuses.Num();
	ProceduralMesh->MarkRenderStateDirty();
	UTEST_TRUE("Refresh scheduled on the Lite component", Lite->IsRefreshInProgress());
	UTEST_TRUE("Refresh completed", TickUntilIdleWithRendering(Harness));
	UTEST_EQUAL("Lite regenerated once", Harness.GenerationStatuses.Num(), NumGenerations + 1);

	Resource = FindManagedResource<UPCGManagedProceduralISMComponent>(Lite);
	UTEST_NOT_NULL("Procedural ISM resource kept through the refresh", Resource);
	UTEST_NOT_NULL("Procedural ISM component kept through the refresh", Resource->GetComponent());
	UTEST_EQUAL("Instances restored", Resource->GetComponent()->GetNumInstances(), NumInstances);

	const TWeakObjectPtr<UPCGProceduralISMComponent> WeakProceduralMesh = Resource->GetComponent();
	UTEST_TRUE("Cleanup accepted", Cleanup(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Cleanup completed", TickUntilIdleWithRendering(Harness));
	UTEST_EQUAL("No resource left", CountManagedResources(Lite), 0);
	UTEST_NULL("Procedural ISM component destroyed", WeakProceduralMesh.Get());

	return true;
}

#endif // WITH_EDITOR
