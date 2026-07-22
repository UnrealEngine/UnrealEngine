// Copyright Epic Games, Inc. All Rights Reserved.

#include "CatChannelSchemaMigrationCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "CatChannelSchemaSet.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogCatSchemaMigration, Log, All);

namespace CatChannelSchemaMigrationPrivate
{
	// Localization namespace for every CAT FriendlyName. Keys are derived from the schema Name so a
	// re-run (or in-editor edit) reuses the same key and existing translations survive. Keep this
	// namespace stable -- changing it orphans all prior translations.
	static const TCHAR* const LocNamespace = TEXT("CatChannelSchema");

	static const TCHAR* const DefaultPackagePath = TEXT("/MetasoundExperimental/Schemas/ChannelAgnostic/CatChannelSchemaSet");

	// Build an FText carrying a deterministic namespace+key so UGatherTextFromAssetsCommandlet emits a
	// stable manifest entry. ChangeKey is editor-only; the commandlet is editor-only too, so this is
	// always available here.
	static FText MakeKeyedFriendlyName(const FName SchemaName, const FString& InFriendlyName)
	{
#if WITH_EDITORONLY_DATA
		const FText Source = FText::AsCultureInvariant(InFriendlyName);
		return FText::ChangeKey(FTextKey(LocNamespace), FTextKey(SchemaName.ToString()), Source);
#else
		return FText::FromString(InFriendlyName);
#endif
	}

	// Box a JSON-parsed schema for the asset, re-keying its FriendlyName so the asset loc gather emits a
	// stable manifest entry. The concrete struct type is preserved in the TInstancedStruct, so no
	// field-by-field copy is needed and nothing can silently drift as schema structs gain fields.
	template<typename TSchema>
	static TInstancedStruct<FCatDataTypeSchema> ToEntry(const TSchema& In)
	{
		TSchema Schema = In;
		Schema.FriendlyName = MakeKeyedFriendlyName(In.Name, In.FriendlyName.ToString());
		return TInstancedStruct<FCatDataTypeSchema>::Make<TSchema>(Schema);
	}
}

UCatChannelSchemaMigrationCommandlet::UCatChannelSchemaMigrationCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UCatChannelSchemaMigrationCommandlet::Main(const FString& Params)
{
	using namespace CatChannelSchemaMigrationPrivate;

	// Resolve args (both optional).
	FString ContentPath;
	if (!FParse::Value(*Params, TEXT("ContentPath="), ContentPath) || ContentPath.IsEmpty())
	{
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetasoundExperimental")); Plugin.IsValid())
		{
			ContentPath = Plugin->GetContentDir();
		}
		else
		{
			UE_LOG(LogCatSchemaMigration, Error, TEXT("Could not resolve MetasoundExperimental plugin content dir; pass -ContentPath=<dir>."));
			return 1;
		}
	}

	FString PackagePath;
	if (!FParse::Value(*Params, TEXT("PackagePath="), PackagePath) || PackagePath.IsEmpty())
	{
		PackagePath = DefaultPackagePath;
	}

	// 1. Deserialize the loose JSON via the shared MetasoundFrontend parser (no registration).
	TArray<FCatDiscreteDataSchema>		Discrete;
	TArray<FCatSoundfieldDataSchema>	Soundfield;
	TArray<FCatCompositeDataSchema>		Composite;
	Metasound::DeserializeCatSchemasFromJson(ContentPath, Discrete, Soundfield, Composite);

	const int32 TotalRead = Discrete.Num() + Soundfield.Num() + Composite.Num();
	if (TotalRead == 0)
	{
		UE_LOG(LogCatSchemaMigration, Error, TEXT("No CAT schema .json found under [%s]. Nothing to migrate."), *ContentPath);
		return 1;
	}
	UE_LOG(LogCatSchemaMigration, Display, TEXT("Read %d CAT schemas (%d discrete, %d soundfield, %d composite) from [%s]."),
		TotalRead, Discrete.Num(), Soundfield.Num(), Composite.Num(), *ContentPath);

	// 2. Create the package + asset.
	UPackage* Package = CreatePackage(*PackagePath);
	if (!Package)
	{
		UE_LOG(LogCatSchemaMigration, Error, TEXT("Failed to create package [%s]."), *PackagePath);
		return 1;
	}

	const FName AssetName(*FPackageName::GetShortName(PackagePath));
	UCatChannelSchemaSet* Asset = NewObject<UCatChannelSchemaSet>(Package, AssetName, RF_Public | RF_Standalone);
	if (!Asset)
	{
		UE_LOG(LogCatSchemaMigration, Error, TEXT("Failed to create UCatChannelSchemaSet [%s]."), *AssetName.ToString());
		return 1;
	}

	// 3. Populate: re-key each FriendlyName for loc and box the schema polymorphically (single Schemas
	// list, concrete type preserved).
	Asset->Schemas.Reserve(TotalRead);
	for (const FCatDiscreteDataSchema& In : Discrete)
	{
		Asset->Schemas.Add(ToEntry(In));
	}
	for (const FCatSoundfieldDataSchema& In : Soundfield)
	{
		Asset->Schemas.Add(ToEntry(In));
	}
	for (const FCatCompositeDataSchema& In : Composite)
	{
		Asset->Schemas.Add(ToEntry(In));
	}

	// 4. Register + save.
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->MarkPackageDirty();
	Package->MarkPackageDirty();
	Package->MarkAsFullyLoaded();

	const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;

	if (!UPackage::SavePackage(Package, Asset, *Filename, SaveArgs))
	{
		UE_LOG(LogCatSchemaMigration, Error, TEXT("Failed to save package [%s]."), *Filename);
		return 1;
	}

	UE_LOG(LogCatSchemaMigration, Display, TEXT("Saved CAT schema asset to [%s] (%d schemas)."), *Filename, TotalRead);
	return 0;
}
