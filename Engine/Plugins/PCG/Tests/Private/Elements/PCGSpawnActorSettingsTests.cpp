// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Spawn Actor Settings Tests
//
// Tests for UPCGSpawnActorSettings (Engine/Plugins/PCG/Source/PCG/Public/Elements/PCGSpawnActor.h).
//
// The node reads the class-default PCG component of the actor class it spawns to find the graph it merges as a subgraph.
// The spawned actors may carry either actor-component class, so the lookup is checked against both.
//
// Test summary:
//
// Subgraph lookup:
//  - SubgraphFromLiteTemplate:     the class-default Lite component's graph instance is the subgraph, none without a graph
//  - SubgraphFromLegacyTemplate:   the class-default legacy component's graph instance is the subgraph, none once deactivated
// =============================================================================

#include "TestHarness.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGSubgraph.h"
#include "PCGTestsCommon.h"
#include "Elements/PCGSpawnActor.h"
#include "Tests/Elements/PCGSpawnActorNestedComponentTestActors.h"

#include "Misc/ScopeExit.h"

namespace PCGSpawnActorSettingsTests
{
	template <typename ActorType>
	UPCGComponentBase* GetTemplateComponent()
	{
		return ActorType::StaticClass()->template GetDefaultObject<ActorType>()->PCGComponent;
	}

	/** Assigns a graph on the class-default component the node reads, and clears it afterwards. */
	struct FScopedTemplateGraph
	{
		FScopedTemplateGraph(UPCGComponentBase* InTemplateComponent, UPCGGraph* InGraph)
			: TemplateComponent(InTemplateComponent)
		{
			TemplateComponent->SetGraphInterface(InGraph);
		}

		~FScopedTemplateGraph()
		{
			TemplateComponent->SetGraphInterface(nullptr);
		}

		UPCGComponentBase* TemplateComponent = nullptr;
	};

	/** The subgraph of a node spawning the class, resolved through the interface the graph compiler uses. */
	UPCGGraphInterface* GetSubgraph(TSubclassOf<AActor> InSpawnedClass)
	{
		UPCGSpawnActorSettings* Settings = NewObject<UPCGSpawnActorSettings>();
		Settings->SetTemplateActorClass(InSpawnedClass);

		const UPCGBaseSubgraphSettings* SubgraphSettings = Settings;
		return SubgraphSettings->GetSubgraphInterface();
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTest, "PCG::SpawnActor::SubgraphFromLiteTemplate", "[PCG][SpawnActor][Subgraph]")
{
	using namespace PCGSpawnActorSettingsTests;
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
	UPCGComponentBase* TemplateComponent = GetTemplateComponent<APCGSpawnActorTestActorWithLiteComponent>();
	REQUIRE(TemplateComponent != nullptr);

	CHECK(GetSubgraph(APCGSpawnActorTestActorWithLiteComponent::StaticClass()) == nullptr);

	{
		FScopedTemplateGraph TemplateGraph(TemplateComponent, NewObject<UPCGGraph>());
		CHECK(GetSubgraph(APCGSpawnActorTestActorWithLiteComponent::StaticClass()) == TemplateComponent->GetGraphInstance());
	}

	CHECK(GetSubgraph(APCGSpawnActorTestActorWithLiteComponent::StaticClass()) == nullptr);
	PCGTests::ExpectNoErrorsOrWarnings(LogCapture);
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTest, "PCG::SpawnActor::SubgraphFromLegacyTemplate", "[PCG][SpawnActor][Subgraph]")
{
	using namespace PCGSpawnActorSettingsTests;
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/false);
	UPCGComponent* TemplateComponent = CastChecked<UPCGComponent>(GetTemplateComponent<APCGSpawnActorTestActorWithLegacyComponent>());
	FScopedTemplateGraph TemplateGraph(TemplateComponent, NewObject<UPCGGraph>());

	CHECK(GetSubgraph(APCGSpawnActorTestActorWithLegacyComponent::StaticClass()) == TemplateComponent->GetGraphInstance());

	// A deactivated legacy component does not contribute its graph, as before the shared base.
	TemplateComponent->bActivated = false;
	ON_SCOPE_EXIT
	{
		TemplateComponent->bActivated = true;
	};

	CHECK(GetSubgraph(APCGSpawnActorTestActorWithLegacyComponent::StaticClass()) == nullptr);
	PCGTests::ExpectNoErrorsOrWarnings(LogCapture);
}
