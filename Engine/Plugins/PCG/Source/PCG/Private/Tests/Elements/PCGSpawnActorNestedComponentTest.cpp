// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGManagedActors.h"
#include "PCGNode.h"
#include "Elements/PCGSpawnActor.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"
#include "Tests/Elements/PCGSpawnActorNestedComponentTestActors.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

#if WITH_EDITOR

/** Spawn Actor generating the PCG components of the actors it spawns, legacy and Lite, from a legacy or a Lite parent. */
namespace PCGSpawnActorNestedComponentTest
{
	using namespace PCGComponentTestCommon;

	constexpr int32 NumSpawnedActors = 2;

	/**
	 * Graph spawning one actor of the class per point, generating their PCG components as the option and trigger dictate.
	 * The spawned actors are copies of the node's template actor, which carries the nested graph; the class default only tells the node
	 * that the class has a PCG component with a graph, since a native class instance takes its values from its constructor.
	 */
	template <typename ActorType>
	UPCGGraph* MakeSpawnActorGraph(UPCGGraph* InNestedGraph, EPCGSpawnActorOption InOption, EPCGSpawnActorGenerationTrigger InTrigger, TFunctionRef<void(ActorType*)> InConfigureTemplateActor)
	{
		TArray<FTransform> Transforms;
		for (int32 Index = 0; Index < NumSpawnedActors; ++Index)
		{
			Transforms.Emplace(FVector(300.0 * Index, 0.0, 0.0));
		}

		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, Transforms);

		UPCGSpawnActorSettings* Settings = nullptr;
		UPCGNode* SpawnActorNode = Graph->AddNodeOfType<UPCGSpawnActorSettings>(Settings);
		Settings->Option = InOption;
		Settings->GenerationTrigger = InTrigger;
		// Attached rather than in an outliner folder: the folder registration of the editor data storage outlives the transient test world and warns at teardown.
		Settings->AttachOptions = EPCGAttachOptions::Attached;
		Settings->SetTemplateActorClass(ActorType::StaticClass());
		Settings->SetAllowTemplateActorEditing(true);

		ActorType* TemplateActor = CastChecked<ActorType>(Settings->TemplateActor);
		TemplateActor->PCGComponent->SetGraphInterface(InNestedGraph);
		InConfigureTemplateActor(TemplateActor);

		Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnActorNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(SpawnActorNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}

	/** Assigns the graph on the class-default component, which the node reads to know that the spawned actors carry a PCG component, and clears it afterwards. */
	template <typename ActorType>
	struct FScopedTemplateGraph
	{
		explicit FScopedTemplateGraph(UPCGGraph* InGraph)
		{
			GetTemplateComponent()->SetGraphInterface(InGraph);
		}

		~FScopedTemplateGraph()
		{
			GetTemplateComponent()->SetGraphInterface(nullptr);
		}

		static UPCGComponentBase* GetTemplateComponent()
		{
			return ActorType::StaticClass()->template GetDefaultObject<ActorType>()->PCGComponent;
		}
	};

	/** The PCG components of the actors the parent spawned. */
	TArray<UPCGComponentBase*> GetNestedComponents(UPCGComponentBase* InParent)
	{
		TArray<UPCGComponentBase*> NestedComponents;
		if (const UPCGManagedActors* ManagedActors = FindManagedResource<UPCGManagedActors>(InParent))
		{
			for (const TSoftObjectPtr<AActor>& SpawnedActor : ManagedActors->GetConstGeneratedActors())
			{
				if (const AActor* LoadedActor = SpawnedActor.Get())
				{
					TInlineComponentArray<UPCGComponentBase*, 1> Components(LoadedActor);
					NestedComponents.Append(Components);
				}
			}
		}

		return NestedComponents;
	}
}

class FPCGSpawnActorNestedComponentTest : public PCGComponentTestCommon::FComponentAutomationTest
{
public:
	using FComponentAutomationTest::FComponentAutomationTest;

protected:
	/** Parent component with the Spawn Actor graph assigned, on a fresh actor. The spawned actors' component generates the cube graph. */
	template <typename ParentType, typename ActorType>
	ParentType* AddParent(PCGComponentTestCommon::FWorldHarness& Harness, EPCGSpawnActorOption InOption, EPCGSpawnActorGenerationTrigger InTrigger, TFunctionRef<void(ActorType*)> InConfigureTemplateActor = [](ActorType*) {})
	{
		ParentType* Parent = Harness.AddComponent<ParentType>(Harness.SpawnActor());
		Harness.AssignGraph(Parent, PCGSpawnActorNestedComponentTest::MakeSpawnActorGraph<ActorType>(PCGComponentTestCommon::MakeMeshGraph(), InOption, InTrigger, InConfigureTemplateActor));
		return Parent;
	}

	/** Generates the parent to completion and collects the PCG components of the actors it spawned. */
	bool GenerateParent(PCGComponentTestCommon::FWorldHarness& Harness, UPCGComponentBase* InParent, TArray<UPCGComponentBase*>& OutNestedComponents)
	{
		UTEST_TRUE("Parent generation accepted", PCGComponentTestCommon::Generate(InParent) != InvalidPCGTaskId);
		UTEST_TRUE("Parent generation completed", Harness.TickUntilIdle());
		UTEST_TRUE("Parent is generated", InParent->GetExecutionState().IsGenerated());

		OutNestedComponents = PCGSpawnActorNestedComponentTest::GetNestedComponents(InParent);
		UTEST_EQUAL("One PCG component per spawned actor", OutNestedComponents.Num(), PCGSpawnActorNestedComponentTest::NumSpawnedActors);
		return true;
	}

	/** Every nested component spawned its cube on its own actor. The legacy component runs as a bare subgraph and never records itself as generated. */
	bool TestNestedContentGenerated(TConstArrayView<UPCGComponentBase*> InNestedComponents, bool bExpectGeneratedState)
	{
		for (UPCGComponentBase* NestedComponent : InNestedComponents)
		{
			UInstancedStaticMeshComponent* Mesh = PCGComponentTestCommon::FindSpawnedMeshComponent(NestedComponent);
			UTEST_NOT_NULL("Nested component spawned its mesh", Mesh);
			UTEST_TRUE("Mesh is on the spawned actor", Mesh->GetOwner() == NestedComponent->GetOwner());
			UTEST_EQUAL("One instance", Mesh->GetInstanceCount(), 1);

			if (bExpectGeneratedState)
			{
				UTEST_TRUE("Nested component is generated", NestedComponent->GetExecutionState().IsGenerated());
			}
		}

		return true;
	}

	bool TestNestedContentAbsent(TConstArrayView<UPCGComponentBase*> InNestedComponents)
	{
		for (const UPCGComponentBase* NestedComponent : InNestedComponents)
		{
			UTEST_FALSE("Nested component left ungenerated", NestedComponent->GetExecutionState().IsGenerated());
			UTEST_EQUAL("Nested component has no resource", PCGComponentTestCommon::CountManagedResources(NestedComponent), 0);
		}

		return true;
	}

	/** Cleaning up the parent releases the nested content before the spawned actors go away. */
	bool TestCleanupReleasesNestedContent(PCGComponentTestCommon::FWorldHarness& Harness, UPCGComponentBase* InParent, TConstArrayView<UPCGComponentBase*> InNestedComponents)
	{
		TArray<TWeakObjectPtr<AActor>> SpawnedActors;
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Meshes;
		for (UPCGComponentBase* NestedComponent : InNestedComponents)
		{
			SpawnedActors.Add(NestedComponent->GetOwner());
			Meshes.Add(PCGComponentTestCommon::FindSpawnedMeshComponent(NestedComponent));
		}

		UTEST_TRUE("Parent cleanup accepted", PCGComponentTestCommon::Cleanup(InParent) != InvalidPCGTaskId);
		UTEST_TRUE("Parent cleanup completed", Harness.TickUntilIdle());
		UTEST_EQUAL("Parent has no resource left", PCGComponentTestCommon::CountManagedResources(InParent), 0);

		for (int32 Index = 0; Index < SpawnedActors.Num(); ++Index)
		{
			UTEST_NULL("Nested mesh released", Meshes[Index].Get());
			UTEST_NULL("Spawned actor destroyed", SpawnedActors[Index].Get());
		}

		return true;
	}

};

/** Cases generating a nested legacy component, which the element schedules as a bare subgraph. */
class FPCGSpawnActorNestedLegacyComponentTest : public FPCGSpawnActorNestedComponentTest
{
public:
	using FPCGSpawnActorNestedComponentTest::FPCGSpawnActorNestedComponentTest;

	/** The bare subgraph trips the pre-graph task-id ensure, which predates the shared base and is not under test here. */
	void IgnoreLegacyBareSubgraphEnsure()
	{
		AddExpectedErrorPlain(TEXT("Ensure condition failed: GetGenerationTaskId() != InvalidPCGTaskId"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/-1);
	}

	/** The ensure's callstack is reported line by line through the output device category. */
	virtual bool ShouldCaptureLogCategory(const FName& Category) const override
	{
		static const FName OutputDeviceCategory(TEXT("LogOutputDevice"));
		return Category != OutputDeviceCategory;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorLiteSpawnsLiteTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.LiteSpawnsLite", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorLiteSpawnsLiteTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLiteComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponentLite* Parent = AddParent<UPCGComponentLite, APCGSpawnActorTestActorWithLiteComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::Default);

	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	for (const UPCGComponentBase* NestedComponent : NestedComponents)
	{
		UTEST_TRUE("Spawned actor carries a Lite component", NestedComponent->IsA<UPCGComponentLite>());
	}

	UTEST_TRUE("Nested Lite components generated", TestNestedContentGenerated(NestedComponents, /*bExpectGeneratedState=*/true));
	UTEST_TRUE("Cleanup releases the nested content", TestCleanupReleasesNestedContent(Harness, Parent, NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorLegacySpawnsLiteTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.LegacySpawnsLite", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorLegacySpawnsLiteTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLiteComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponent* Parent = AddParent<UPCGComponent, APCGSpawnActorTestActorWithLiteComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::Default);

	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	UTEST_TRUE("Nested Lite components generated", TestNestedContentGenerated(NestedComponents, /*bExpectGeneratedState=*/true));
	UTEST_TRUE("Cleanup releases the nested content", TestCleanupReleasesNestedContent(Harness, Parent, NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorLiteSpawnsLegacyTest, FPCGSpawnActorNestedLegacyComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.LiteSpawnsLegacy", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorLiteSpawnsLegacyTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	IgnoreLegacyBareSubgraphEnsure();

	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLegacyComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponentLite* Parent = AddParent<UPCGComponentLite, APCGSpawnActorTestActorWithLegacyComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::Default);

	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	for (const UPCGComponentBase* NestedComponent : NestedComponents)
	{
		UTEST_TRUE("Spawned actor carries a legacy component", NestedComponent->IsA<UPCGComponent>());
	}

	UTEST_TRUE("Nested legacy components generated", TestNestedContentGenerated(NestedComponents, /*bExpectGeneratedState=*/false));
	UTEST_TRUE("Cleanup releases the nested content", TestCleanupReleasesNestedContent(Harness, Parent, NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorDoNotGenerateNestedTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.DoNotGenerateLeavesNestedUngenerated", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorDoNotGenerateNestedTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLiteComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponentLite* Parent = AddParent<UPCGComponentLite, APCGSpawnActorTestActorWithLiteComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::DoNotGenerate);

	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	UTEST_TRUE("Nested components untouched", TestNestedContentAbsent(NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorLegacyTriggerOptsOutTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.LegacyTriggerOptsOutOfDefaultGeneration", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorLegacyTriggerOptsOutTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLegacyComponent> TemplateGraph(MakeMeshGraph());

	// The default trigger only generates legacy components that generate on load.
	UPCGComponentLite* Parent = AddParent<UPCGComponentLite, APCGSpawnActorTestActorWithLegacyComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::Default,
		[](APCGSpawnActorTestActorWithLegacyComponent* TemplateActor) { TemplateActor->PCGComponent->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand; });

	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	for (const UPCGComponentBase* NestedComponent : NestedComponents)
	{
		UTEST_TRUE("Spawned component copied the template trigger", CastChecked<UPCGComponent>(NestedComponent)->GenerationTrigger == EPCGComponentGenerationTrigger::GenerateOnDemand);
	}

	UTEST_TRUE("Nested components untouched", TestNestedContentAbsent(NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorNestedLiteRefusedInGameWorldTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.NestedLiteRefusedInGameWorld", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorNestedLiteRefusedInGameWorldTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness(EWorldType::Game);
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLiteComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponent* Parent = AddParent<UPCGComponent, APCGSpawnActorTestActorWithLiteComponent>(Harness, EPCGSpawnActorOption::NoMerging, EPCGSpawnActorGenerationTrigger::ForceGenerate);

	// The parent spawns the actors, but a Lite component only generates in editor worlds, even when forced by its parent.
	TArray<UPCGComponentBase*> NestedComponents;
	UTEST_TRUE("Parent generated", GenerateParent(Harness, Parent, NestedComponents));
	UTEST_TRUE("Nested Lite components refused", TestNestedContentAbsent(NestedComponents));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSpawnActorMergedLiteGraphTest, FPCGSpawnActorNestedComponentTest, "Plugins.PCG.SpawnActor.NestedComponents.MergedLiteGraphRunsWithParent", PCGTestsCommon::TestFlags)

bool FPCGSpawnActorMergedLiteGraphTest::RunTest(const FString& Parameters)
{
	using namespace PCGSpawnActorNestedComponentTest;
	FWorldHarness Harness;
	FScopedTemplateGraph<APCGSpawnActorTestActorWithLiteComponent> TemplateGraph(MakeMeshGraph());
	UPCGComponentLite* Parent = AddParent<UPCGComponentLite, APCGSpawnActorTestActorWithLiteComponent>(Harness, EPCGSpawnActorOption::MergePCGOnly, EPCGSpawnActorGenerationTrigger::Default);

	// Merged, the class default's graph is inlined as a static subgraph of the parent, which takes the node's inputs: nothing is spawned and the
	// template graph's cube lands on the parent's actor.
	UTEST_TRUE("Parent generation accepted", Generate(Parent) != InvalidPCGTaskId);
	UTEST_TRUE("Parent generation completed", Harness.TickUntilIdle());
	UTEST_TRUE("Parent is generated", Parent->GetExecutionState().IsGenerated());
	UTEST_NULL("No actor spawned", FindManagedResource<UPCGManagedActors>(Parent));

	UInstancedStaticMeshComponent* ParentMesh = FindSpawnedMeshComponent(Parent);
	UTEST_NOT_NULL("Parent spawned the template graph's mesh", ParentMesh);
	UTEST_TRUE("Mesh is on the parent's actor", ParentMesh->GetOwner() == Parent->GetOwner());
	UTEST_EQUAL("One instance, from the template graph's own point", ParentMesh->GetInstanceCount(), 1);

	return true;
}

#endif // WITH_EDITOR
