// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentLite.h"
#include "PCGIsolatedActor.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR

/** Isolating the generated content of an actor whose only PCG component is a Lite one. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGActorHelpersIsolateFromActorTest, PCGComponentTestCommon::FComponentAutomationTest, "Plugins.PCG.ActorHelpers.IsolateFromActor", PCGTestsCommon::TestFlags)

bool FPCGActorHelpersIsolateFromActorTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentTestCommon;
	FWorldHarness Harness;

	AActor* WithoutPCG = Harness.SpawnActor();
	UTEST_NULL("Actor without PCG component is not isolated", UPCGActorHelpers::IsolateFromActor(WithoutPCG, TArray<FName>()));

	AActor* Actor = Harness.SpawnActor();
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Actor, "PCGLite");
	Harness.AssignGraph(Lite, MakeMeshGraph());
	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generated", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* Mesh = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", Mesh);
	UTEST_TRUE("Spawned content is tagged as generated", Mesh->ComponentTags.Contains(PCGHelpers::DefaultPCGTag));

	APCGIsolatedActor* Isolated = Cast<APCGIsolatedActor>(UPCGActorHelpers::IsolateFromActor(Actor, TArray<FName>()));
	UTEST_NOT_NULL("Isolated actor", Isolated);
	UTEST_TRUE("Isolated actor records its origin", Isolated->Origin.Get() == Actor);
	UTEST_TRUE("Mesh component moved to the isolated actor", IsValid(Mesh) && Mesh->GetOwner() == Isolated);
	UTEST_FALSE("Moved content is no longer tagged as generated", Mesh->ComponentTags.Contains(PCGHelpers::DefaultPCGTag));
	UTEST_EQUAL("Lite released its resources", CountManagedResources(Lite), 0);
	UTEST_EQUAL("Generated output moved to the isolated actor", Isolated->Data.TaggedData.Num(), 1);
	UTEST_TRUE("Isolated actor listed from its origin", UPCGActorHelpers::GetIsolatedActorsOriginatingFrom(Actor).Contains(Isolated));
	UTEST_TRUE("Idle", Harness.TickUntilIdle());

	return true;
}

#endif // WITH_EDITOR
