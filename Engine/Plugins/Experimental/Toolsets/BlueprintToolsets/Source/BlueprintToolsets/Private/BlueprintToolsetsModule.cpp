// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslDomain.h"
#include "BlueprintDslShared.h"
#include "BlueprintDslToolset.h"
#include "BlueprintToolset.h"
#include "GraphDsl/GraphDslVocabulary.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

namespace UE::BlueprintToolsets::Private
{
	bool bDslToolsetEnabled = false;
	bool bDslVocabularyValid = false;
	// A value set from ini can arrive before StartupModule, when the registry is not loaded yet.
	bool bModuleStarted = false;

	void SyncDslToolsetRegistration()
	{
		if (!bModuleStarted)
		{
			return;
		}
		const bool bWanted = bDslToolsetEnabled && bDslVocabularyValid;
		const bool bRegistered = UToolsetRegistry::IsToolsetClassRegistered(UBlueprintDslToolset::StaticClass());
		if (bWanted && !bRegistered)
		{
			UToolsetRegistry::RegisterToolsetClass(UBlueprintDslToolset::StaticClass());
		}
		else if (!bWanted && bRegistered)
		{
			UToolsetRegistry::UnregisterToolsetClass(UBlueprintDslToolset::StaticClass());
		}
	}

	FAutoConsoleVariableRef CVarEnableDslToolset(
		TEXT("BlueprintToolsets.EnableDslToolset"),
		bDslToolsetEnabled,
		TEXT("Registers the Blueprint Graph DSL tools (Read, Write, Edit, Docs, Schema). Off by default while the Python Blueprint DSL remains the preferred one."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { SyncDslToolsetRegistration(); }),
		ECVF_Default);
}

/** Registers the Blueprint toolset, and the Blueprint DSL toolset when it is enabled and its vocabulary
 *  validates. Releases domain delegates during shutdown. The domain and Kismet operations provider
 *  are function-statics. */
class FBlueprintToolsetsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		using namespace UE::BlueprintToolsets::Private;

		// Load dependencies explicitly because plugin discovery does not guarantee startup order.
		FModuleManager::Get().LoadModuleChecked(TEXT("GraphDsl"));
		FModuleManager::Get().LoadModuleChecked(TEXT("ToolsetRegistry"));

		UToolsetRegistry::RegisterToolsetClass(UBlueprintToolset::StaticClass());

		// Graph DSL operations require an editor process.
		if (!GIsEditor)
		{
			return;
		}
		FString Error;
		bDslVocabularyValid = UE::GraphDsl::ValidateDomainVocabulary(
			UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get().GetInfo(), Error);
		if (!bDslVocabularyValid)
		{
			// Do not publish a toolset whose dialect cannot be parsed unambiguously.
			UE_LOGF(LogTemp, Warning, "BlueprintDsl: vocabulary validation failed: %ls", *Error);
		}
		bModuleStarted = true;
		SyncDslToolsetRegistration();
	}

	virtual void ShutdownModule() override
	{
		using namespace UE::BlueprintToolsets::Private;

		bModuleStarted = false;
		UToolsetRegistry::UnregisterToolsetClass(UBlueprintDslToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UBlueprintToolset::StaticClass());

		// Engine delegates must not retain callbacks into an unloaded module.
		UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get().UnsubscribeAll();
		UE::GraphDsl::BlueprintDsl::RemoveEngineSubscriptions();
	}
};

IMPLEMENT_MODULE(FBlueprintToolsetsModule, BlueprintToolsets)
