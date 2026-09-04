// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackedEntitiesConfig.h"

#include "HAL/IConsoleManager.h"

#if WITH_EDITORONLY_DATA
namespace UE::EntityPacking
{
	// Note on interactions between these cvars: EnableOnSave and StatsOnlyOnSave are each independently
	// sufficient to trigger the save-time pack analysis (neither requires the other); RemoveSourceOnPack is a
	// "modifier" that only does anything when EnableOnSave is also on, as documented below.

	static bool bPackOnSaveEnabled = false;
	static FAutoConsoleVariableRef CVarPackOnSaveEnabled(
		TEXT("Entity.PackedEntities.EnableOnSave"), bPackOnSaveEnabled,
		TEXT("Whether to pack eligible groups of sibling owned entities (single mesh component, single transform component, no owned entities, no external package) into PackedEntities at interactive editor save time. Never runs during cooking or on templates/archetypes/CDOs - this is an editor-only feature for now. ")
		TEXT("Works standalone - does not require StatsOnlyOnSave. If StatsOnlyOnSave is also enabled, StatsOnlyOnSave wins: the analysis runs and logs, but nothing is written/mutated, regardless of this cvar."),
		ECVF_Default);

	static bool bRemoveSourceEntitiesOnPack = false;
	static FAutoConsoleVariableRef CVarRemoveSourceEntitiesOnPack(
		TEXT("Entity.PackedEntities.RemoveSourceOnPack"), bRemoveSourceEntitiesOnPack,
		TEXT("Whether packing removes the packed source entities from OwnedEntities. Only has any effect when EnableOnSave is also true and StatsOnlyOnSave is false (i.e. only during an actual packing pass) - it is a no-op otherwise, including when only StatsOnlyOnSave is set. ")
		TEXT("The removal is only applied to the saved package (packing never runs during cooking, see EnableOnSave); source entities are restored on the in-memory object once the save completes."),
		ECVF_Default);

	static bool bSkipUnpackOnLoad = false;
	static FAutoConsoleVariableRef CVarSkipUnpackOnLoad(
		TEXT("Entity.PackedEntities.SkipUnpackOnLoad"), bSkipUnpackOnLoad,
		TEXT("Whether to skip automatically unpacking PackedEntities back into OwnedEntities at load time. When enabled, packed groups stay packed (no owned entities are reconstructed for them). ")
		TEXT("Works standalone - does not require any other cvar."),
		ECVF_Default);

	static bool bValidateUnpackOnLoad = false;
	static FAutoConsoleVariableRef CVarValidateUnpackOnLoad(
		TEXT("Entity.PackedEntities.ValidateUnpackOnLoad"), bValidateUnpackOnLoad,
		TEXT("Whether to verify each entity reconstructed by the real unpack at load time against the packed manifest data it was built from (mesh asset, relative transform, names), logging any mismatch. ")
		TEXT("Off by default because it forces a synchronous load of each packed group's mesh asset (to compare against) during entity::Serialize, which the plain unpack path deliberately avoids - unlike the rest of unpacking, this is not free. ")
		TEXT("Works standalone - does not require any other cvar; has no effect while SkipUnpackOnLoad is on, since nothing gets reconstructed to validate."),
		ECVF_Default);

	static bool bStatsOnlyOnSave = false;
	static FAutoConsoleVariableRef CVarStatsOnlyOnSave(
		TEXT("Entity.PackedEntities.StatsOnlyOnSave"), bStatsOnlyOnSave,
		TEXT("Whether to run the packing candidate analysis at save time and log stats only, without writing PackedEntities or mutating OwnedEntities. ")
		TEXT("Works standalone as a dry run - does not require EnableOnSave. Takes precedence over EnableOnSave/RemoveSourceOnPack when enabled: no mutation happens regardless of those settings."),
		ECVF_Default);

	bool IsPackOnSaveEnabled()
	{
		return bPackOnSaveEnabled;
	}

	bool ShouldRemoveSourceEntitiesOnPack()
	{
		return bRemoveSourceEntitiesOnPack;
	}

	bool ShouldSkipUnpackOnLoad()
	{
		return bSkipUnpackOnLoad;
	}

	bool ShouldValidateUnpackOnLoad()
	{
		return bValidateUnpackOnLoad;
	}

	bool IsStatsOnlyOnSaveEnabled()
	{
		return bStatsOnlyOnSave;
	}
}
#endif // WITH_EDITORONLY_DATA
