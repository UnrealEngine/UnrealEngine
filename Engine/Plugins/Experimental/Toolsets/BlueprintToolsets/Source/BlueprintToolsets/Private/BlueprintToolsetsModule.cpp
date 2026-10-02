// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslDomain.h"
#include "BlueprintDslShared.h"
#include "BlueprintDslToolset.h"
#include "GraphDsl/GraphDslVocabulary.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

/** Registers the Blueprint DSL toolset after validating its vocabulary and releases domain
 *  delegates during shutdown. The domain and Kismet operations provider are function-statics. */
class FBlueprintToolsetsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Graph operations require an editor process.
		if (!GIsEditor)
		{
			return;
		}
		// Load dependencies explicitly because plugin discovery does not guarantee startup order.
		FModuleManager::Get().LoadModuleChecked(TEXT("GraphDsl"));
		FModuleManager::Get().LoadModuleChecked(TEXT("ToolsetRegistry"));

		FString Error;
		if (!UE::GraphDsl::ValidateDomainVocabulary(
				UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get().GetInfo(), Error))
		{
			UE_LOGF(LogTemp, Warning, "BlueprintDsl: vocabulary validation failed: %ls", *Error);
			// Do not publish a toolset whose dialect cannot be parsed unambiguously.
			return;
		}

		UToolsetRegistry::RegisterToolsetClass(UBlueprintDslToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UBlueprintDslToolset::StaticClass());

		// Engine delegates must not retain callbacks into an unloaded module.
		UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get().UnsubscribeAll();
		UE::GraphDsl::BlueprintDsl::RemoveEngineSubscriptions();
	}
};

IMPLEMENT_MODULE(FBlueprintToolsetsModule, BlueprintToolsets)
