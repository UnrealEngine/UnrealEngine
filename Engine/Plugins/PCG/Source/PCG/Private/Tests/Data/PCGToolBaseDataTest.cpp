// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "Data/Tool/PCGToolBaseData.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR

/** The resources a tool working data generated, cleaned up when the tool is cancelled, with a Lite component among them. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGToolDataGeneratedResourcesCleanupTest, PCGComponentTestCommon::FComponentAutomationTest, "Plugins.PCG.ToolData.GeneratedResourcesCleanup", PCGTestsCommon::TestFlags)

bool FPCGToolDataGeneratedResourcesCleanupTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentTestCommon;
	FWorldHarness Harness;
	AActor* Actor = Harness.SpawnActor();
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Actor, "PCGLite");
	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>(Actor, "PCGLegacy");
	Harness.AssignGraph(Lite, MakeMeshGraph());
	Harness.AssignGraph(Legacy, MakeMeshGraph());
	UTEST_TRUE("Lite generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Legacy generation accepted", Generate(Legacy) != InvalidPCGTaskId);
	UTEST_TRUE("Both generated", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* LiteMesh = FindSpawnedMeshComponent(Lite);
	UInstancedStaticMeshComponent* LegacyMesh = FindSpawnedMeshComponent(Legacy);
	UTEST_NOT_NULL("Lite mesh component", LiteMesh);
	UTEST_NOT_NULL("Legacy mesh component", LegacyMesh);

	UBoxComponent* PlainComponent = NewObject<UBoxComponent>(Actor, "ToolBox", RF_Transient);
	PlainComponent->RegisterComponent();
	Actor->AddInstanceComponent(PlainComponent);

	FPCGInteractiveToolWorkingDataGeneratedResources Resources;
	Resources.GeneratedComponents.Add(Lite);
	Resources.GeneratedComponents.Add(Legacy);
	Resources.GeneratedComponents.Add(PlainComponent);
	Resources.Cleanup();

	UTEST_TRUE("Resource list emptied", Resources.GeneratedComponents.IsEmpty());
	UTEST_FALSE("Lite destroyed", IsValid(Lite));
	UTEST_FALSE("Legacy destroyed", IsValid(Legacy));
	UTEST_FALSE("Plain component destroyed", IsValid(PlainComponent));
	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	UTEST_FALSE("Lite content released", IsValid(LiteMesh));
	UTEST_FALSE("Legacy content released", IsValid(LegacyMesh));

	return true;
}

#endif // WITH_EDITOR
