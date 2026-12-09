// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/EditorMode/PCGEdModeToolTestSettings.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGVolume.h"
#include "PCGVolumeLite.h"
#include "EditorMode/Tools/Helpers/PCGEdModeActorHelpers.h"
#include "EditorMode/Tools/ManualEdit/PCGManualEditTool.h"
#include "EditorMode/Tools/Query/PCGQueryTool.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Tests/PCGTestsCommon.h"

#include "Editor.h"
#include "ToolContextInterfaces.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEdModeToolTestSettings)

#if WITH_AUTOMATION_TESTS

/** The tool-side component discovery, creation policy and working data storage, run on the Lite component next to a legacy one. */
namespace PCGEdModeToolComponentTest
{
	UPCGGraph* MakeGraphForTool(const FName InToolTag)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		Graph->ToolData.CompatibleToolTags.Add(InToolTag.ToString());
		return Graph;
	}

	/** World-less actor: discovery only reads the owned components. */
	struct FActorHarness
	{
		FActorHarness()
			: Actor(NewObject<AActor>())
		{
		}

		template <typename ComponentType>
		ComponentType* AddComponent()
		{
			ComponentType* Component = NewObject<ComponentType>(Actor);
			Actor->AddOwnedComponent(Component);
			return Component;
		}

		AActor* Actor = nullptr;
	};

	/** Transient actor with a static box root in the editor world, for the paths that register components. Destroyed with the harness. */
	struct FEditorWorldActorHarness
	{
		FEditorWorldActorHarness()
		{
			World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return;
			}

			FActorSpawnParameters SpawnParams;
			SpawnParams.ObjectFlags = RF_Transient;
			Actor = World->SpawnActor<AActor>(SpawnParams);

			UBoxComponent* Bounds = NewObject<UBoxComponent>(Actor, "Bounds", RF_Transient);
			Bounds->SetBoxExtent(FVector(500.0));
			Bounds->SetMobility(EComponentMobility::Static);
			Bounds->RegisterComponent();
			Actor->AddInstanceComponent(Bounds);
			Actor->SetRootComponent(Bounds);
		}

		~FEditorWorldActorHarness()
		{
			if (World && Actor)
			{
				World->DestroyActor(Actor);
			}
		}

		template <typename ComponentType>
		ComponentType* AddComponent(FName InName)
		{
			ComponentType* Component = NewObject<ComponentType>(Actor, InName, RF_Transient);
			Actor->AddInstanceComponent(Component);
			Component->RegisterComponent();
			return Component;
		}

		UWorld* World = nullptr;
		AActor* Actor = nullptr;
	};

	/** The components under test must stay quiet. */
	class FToolComponentAutomationTest : public FPCGTestBaseClass
	{
	public:
		using FPCGTestBaseClass::FPCGTestBaseClass;

		virtual bool ElevateLogWarningsToErrors() override { return true; }
	};
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGEdModeToolComponentDiscoveryTest, PCGEdModeToolComponentTest::FToolComponentAutomationTest, "Plugins.PCG.EditorMode.ToolComponent.Discovery", PCGTestsCommon::TestFlags)

bool FPCGEdModeToolComponentDiscoveryTest::RunTest(const FString& Parameters)
{
	using namespace PCGEdModeToolComponentTest;
	using namespace UE::PCG::EditorMode;
	const FName ToolTag = UPCGEdModeToolTestSettings::ToolTag;

	FActorHarness Harness;
	UTEST_NULL("Actor without PCG component", PCGComponent::Find(Harness.Actor, ToolTag));

	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>();
	UTEST_TRUE("Lite without graph is the fallback", PCGComponent::Find(Harness.Actor, ToolTag) == Lite);

	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>();
	Legacy->SetGraphInterface(MakeGraphForTool(ToolTag));
	UTEST_TRUE("Compatible graph wins over the fallback", PCGComponent::Find(Harness.Actor, ToolTag) == Legacy);

	Lite->ComponentTags.Add(Tags::ToolGeneratedTag);
	Lite->SetGraphInterface(MakeGraphForTool(ToolTag));
	UTEST_TRUE("Tool-created component with a compatible graph wins", PCGComponent::Find(Harness.Actor, ToolTag) == Lite);

	UPCGGraph* OtherToolGraph = MakeGraphForTool("PCGEdModeOtherTool");
	Lite->SetGraphInterface(OtherToolGraph);
	Legacy->SetGraphInterface(OtherToolGraph);
	UTEST_NULL("Components working for another tool are ignored", PCGComponent::Find(Harness.Actor, ToolTag));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGEdModeToolComponentCreationTest, PCGEdModeToolComponentTest::FToolComponentAutomationTest, "Plugins.PCG.EditorMode.ToolComponent.Creation", PCGTestsCommon::TestFlags)

bool FPCGEdModeToolComponentCreationTest::RunTest(const FString& Parameters)
{
	using namespace PCGEdModeToolComponentTest;
	using namespace UE::PCG::EditorMode;
	const FName ToolTag = UPCGEdModeToolTestSettings::ToolTag;

	// The creation policy follows the PCG module option that spawns Lite volumes: it selects the component class and turns a requested PCG volume into a Lite one.
	const bool bPreviousUseLite = FPCGModule::ShouldUsePCGVolumeLite();
	ON_SCOPE_EXIT
	{
		FPCGModule::SetUsePCGVolumeLite(bPreviousUseLite);
	};

	UPCGGraph* VolumeGraph = MakeGraphForTool(ToolTag);
	VolumeGraph->ToolData.InitialActorClassToSpawn = APCGVolume::StaticClass();
	UPCGEdModeToolTestSettings* ToolSettings = NewObject<UPCGEdModeToolTestSettings>();
	ToolSettings->DefaultGraphForTest = VolumeGraph;

	FPCGModule::SetUsePCGVolumeLite(false);
	UTEST_TRUE("Legacy component without the option", ToolSettings->GetWorkingComponentClass() == UPCGComponent::StaticClass());
	UTEST_TRUE("Defaults loaded without the option", ToolSettings->LoadDefaults().HasValue());
	UTEST_TRUE("PCG volume spawned without the option", ToolSettings->ActorClassToSpawn == APCGVolume::StaticClass());

	FPCGModule::SetUsePCGVolumeLite(true);
	UTEST_TRUE("Lite component with the option", ToolSettings->GetWorkingComponentClass() == UPCGComponentLite::StaticClass());
	UTEST_TRUE("Defaults loaded with the option", ToolSettings->LoadDefaults().HasValue());
	UTEST_TRUE("Lite volume spawned with the option", ToolSettings->ActorClassToSpawn == APCGVolumeLite::StaticClass());

	VolumeGraph->ToolData.InitialActorClassToSpawn = AActor::StaticClass();
	UTEST_TRUE("Defaults loaded for a plain actor", ToolSettings->LoadDefaults().HasValue());
	UTEST_TRUE("Other actor classes are spawned as requested", ToolSettings->ActorClassToSpawn == AActor::StaticClass());
	ToolSettings->MarkAsGarbage();

	FEditorWorldActorHarness Harness;
	UTEST_NOT_NULL("Editor world actor", Harness.Actor);

	UPCGComponentBase* Created = PCGComponent::Create(Harness.Actor, "PCGToolComponent", UPCGComponentLite::StaticClass());
	UTEST_NOT_NULL("Created component", Created);
	UTEST_TRUE("Created component has the requested class", Created->IsA<UPCGComponentLite>());
	UTEST_TRUE("Created component is marked as tool-created", Created->ComponentHasTag(Tags::ToolGeneratedTag));
	UTEST_TRUE("Created component is registered", Created->IsRegistered());
	UTEST_TRUE("Created component is an instance component", Harness.Actor->GetInstanceComponents().Contains(Created));
	UTEST_TRUE("Created component found as the fallback", PCGComponent::Find(Harness.Actor, ToolTag) == Created);

	Created->SetGraphInterface(MakeGraphForTool(ToolTag));
	UTEST_TRUE("Created component found through its tag and graph", PCGComponent::Find(Harness.Actor, ToolTag) == Created);

	UPCGComponentBase* Legacy = PCGComponent::Create(Harness.Actor, "PCGToolComponent", UPCGComponent::StaticClass());
	UTEST_NOT_NULL("Second component", Legacy);
	UTEST_TRUE("Second component has its own class", Legacy->IsA<UPCGComponent>());
	UTEST_TRUE("Second component has a unique name", Legacy->GetFName() != Created->GetFName());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGEdModeToolComponentWorkingDataTest, PCGEdModeToolComponentTest::FToolComponentAutomationTest, "Plugins.PCG.EditorMode.ToolComponent.WorkingData", PCGTestsCommon::TestFlags)

bool FPCGEdModeToolComponentWorkingDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGEdModeToolComponentTest;
	const FName ToolTag = UPCGEdModeToolTestSettings::ToolTag;

	FEditorWorldActorHarness Harness;
	UTEST_NOT_NULL("Editor world actor", Harness.Actor);
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>("PCGLite");
	Lite->SetGraphInterface(MakeGraphForTool(ToolTag));

	UPCGEdModeToolTestSettings* FirstSession = NewObject<UPCGEdModeToolTestSettings>();
	FirstSession->EditActor = Harness.Actor;
	UTEST_TRUE("Working component is the Lite", FirstSession->GetWorkingPCGComponent() == Lite);
	UTEST_TRUE("Working execution source is the Lite", FirstSession->GetWorkingGraphExecutionSource() == static_cast<IPCGGraphExecutionSource*>(Lite));
	UTEST_TRUE("Graph instance comes from the Lite", FirstSession->GetGraphInstance() == Lite->GetGraphInstance());
	UTEST_FALSE("No working data before initialization", FirstSession->GetTypedWorkingData().IsValid());

	UTEST_TRUE("Working data created", FirstSession->InitializeWorkingData());
	const FConstSharedStruct FirstData = FirstSession->GetTypedWorkingData();
	UTEST_TRUE("Working data readable", FirstData.IsValid());
	const FPCGSourceDataContainer* SourceDataContainer = Lite->GetExecutionState().GetSourceDataContainer();
	UTEST_NOT_NULL("Lite source data container", SourceDataContainer);
	UTEST_TRUE("Working data stored on the Lite", SourceDataContainer->Get<FPCGInteractiveToolWorkingData>(FirstSession->GetWorkingDataIdentifier()).IsValid());

	// A later session on the same actor finds the component and its data instead of creating new ones.
	UPCGEdModeToolTestSettings* SecondSession = NewObject<UPCGEdModeToolTestSettings>();
	SecondSession->EditActor = Harness.Actor;
	UTEST_TRUE("Second session finds the same component", SecondSession->GetWorkingPCGComponent() == Lite);
	UTEST_FALSE("Second session reuses the working data", SecondSession->InitializeWorkingData());
	UTEST_TRUE("Second session reads the same working data", SecondSession->GetTypedWorkingData().GetMemory() == FirstData.GetMemory());
	SecondSession->MarkAsGarbage();

	// Shutdown regenerates the working component through its execution state.
	UTEST_FALSE("Lite idle before shutdown", Lite->IsGenerating());
	FirstSession->Shutdown();
	UTEST_TRUE("Shutdown scheduled the regeneration", Lite->IsGenerating());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGEdModeToolComponentSelectionTest, PCGEdModeToolComponentTest::FToolComponentAutomationTest, "Plugins.PCG.EditorMode.ToolComponent.Selection", PCGTestsCommon::TestFlags)

bool FPCGEdModeToolComponentSelectionTest::RunTest(const FString& Parameters)
{
	using namespace PCGEdModeToolComponentTest;

	FActorHarness WithLite;
	UPCGComponentLite* Lite = WithLite.AddComponent<UPCGComponentLite>();
	FActorHarness WithoutPCG;

	UPCGManualEditToolBuilder* ManualEditBuilder = NewObject<UPCGManualEditToolBuilder>();
	FToolBuilderState Selection;
	Selection.SelectedActors.Add(WithLite.Actor);
	UTEST_FALSE("Manual edit needs a graph", ManualEditBuilder->CanBuildTool(Selection));

	Lite->SetGraphInterface(NewObject<UPCGGraph>());
	UTEST_TRUE("Manual edit accepts a Lite with a graph", ManualEditBuilder->CanBuildTool(Selection));

	Selection.SelectedActors.Add(WithoutPCG.Actor);
	UTEST_FALSE("Manual edit needs a single actor", ManualEditBuilder->CanBuildTool(Selection));

	UPCGInteractiveToolSettings_Isolate* IsolateSettings = NewObject<UPCGInteractiveToolSettings_Isolate>();
	UTEST_TRUE("Isolate accepts an actor with a Lite", IsolateSettings->IsSelectionAllowed(WithLite.Actor, /*bInSelection=*/true));
	UTEST_FALSE("Isolate rejects an actor without PCG component", IsolateSettings->IsSelectionAllowed(WithoutPCG.Actor, /*bInSelection=*/true));

	return true;
}

#endif // WITH_AUTOMATION_TESTS
