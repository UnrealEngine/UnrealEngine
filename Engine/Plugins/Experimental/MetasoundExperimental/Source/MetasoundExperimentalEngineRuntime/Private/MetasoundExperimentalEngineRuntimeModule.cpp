// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundExperimentalEngineRuntimeModule.h"

#include "CatChannelSchemaSet.h"
#include "CatChannelSettings.h"
#include "HAL/IConsoleManager.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundLog.h"
#include "Modules/ModuleManager.h"

namespace MetasoundExperimentalEngineRuntimePrivate
{
	// Rollback switch for the UE-382968 cutover: true = cooked UCatChannelSchemaSet asset, false =
	// legacy loose JSON. Read once at startup, so set it via config / command line (a runtime toggle
	// won't re-trigger the once-only load).
	static bool bUseCatSchemaAsset = true;
	static FAutoConsoleVariableRef CVarUseCatSchemaAsset(
		TEXT("au.MetaSound.Cat.UseSchemaAsset"),
		bUseCatSchemaAsset,
		TEXT("When true (default), the concrete Channel Agnostic Type (CAT) formats are loaded from the cooked UCatChannelSchemaSet asset; when false, they fall back to the legacy loose-JSON source."),
		ECVF_Default);

	// CAT schema provider backed by the configured cooked asset. Returns false (falling back to loose
	// JSON) when the asset is unset or fails to load. Fills the caller-owned arrays that back the
	// FCatSchemaSet views, so nothing dangles.
	static bool ProvideCatSchemasFromAsset(
		TArray<FCatDiscreteDataSchema>& OutDiscrete,
		TArray<FCatSoundfieldDataSchema>& OutSoundfield,
		TArray<FCatCompositeDataSchema>& OutComposite)
	{
		const UCatChannelSettings* Settings = GetDefault<UCatChannelSettings>();
		if (!Settings)
		{
			return false;
		}

		const UCatChannelSchemaSet* SchemaSet = Settings->SchemaSet.LoadSynchronous();
		if (!SchemaSet)
		{
			UE_LOGF(LogMetaSound, Warning, "CAT schema-set asset [%ls] is unset or failed to load; falling back to loose-JSON CAT schemas.",
				*Settings->SchemaSet.ToString());
			return false;
		}

		SchemaSet->ConvertToSchemas(OutDiscrete, OutSoundfield, OutComposite);
		return true;
	}
}

void FMetasoundExperimentalEngineRuntimeModule::StartupModule()
{
	using namespace MetasoundExperimentalEngineRuntimePrivate;

	FModuleManager::Get().LoadModule("AudioExperimentalRuntime");

	// Install the provider before the once-only schema load so the asset wins over the loose-JSON
	// fallback. MetasoundExperimentalRuntime no longer triggers the load itself, so this Engine-aware
	// module (the only one that can load a UDataAsset) installs the provider first; the lazy
	// default-format path is the safety net if neither fires.
	if (bUseCatSchemaAsset)
	{
		Metasound::SetCatSchemaProvider(&ProvideCatSchemasFromAsset);
	}
	Metasound::EnsureChannelAgnosticDataSchemasLoaded();

	METASOUND_REGISTER_ITEMS_IN_MODULE
}

void FMetasoundExperimentalEngineRuntimeModule::ShutdownModule()
{
	// Clear the provider we installed in StartupModule so the MetasoundFrontend load-state singleton
	// (which outlives this module) doesn't retain a pointer into this now-unloading module. Otherwise a
	// later EnsureChannelAgnosticDataSchemasLoaded (e.g. after an UnloadAll reset the load-once flag)
	// would call through a dangling function pointer. An empty provider makes EnsureLoaded fall back to
	// the loose-JSON source, which is the correct behaviour once the asset-backed module is gone.
	Metasound::SetCatSchemaProvider(nullptr);

	METASOUND_UNREGISTER_ITEMS_IN_MODULE
}

METASOUND_IMPLEMENT_MODULE_REGISTRATION_LIST
IMPLEMENT_MODULE(FMetasoundExperimentalEngineRuntimeModule, MetasoundExperimentalEngineRuntime);

