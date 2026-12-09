// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	static const TCHAR* const DefaultPackagePath = TEXT("/Metasound/Schemas/ChannelAgnostic/CatChannelSchemaSet");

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

	// Speaker display names get their own key space, so a speaker and a format can share a name.
	static FCatSpeakerSchema ToSpeakerEntry(const FCatSpeakerSchema& In)
	{
		FCatSpeakerSchema Speaker = In;
		Speaker.DisplayName = MakeKeyedFriendlyName(*FString::Printf(TEXT("Speaker.%s"), *In.ID.ToString()), In.DisplayName.ToString());
		return Speaker;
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
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Metasound")); Plugin.IsValid())
		{
			ContentPath = Plugin->GetContentDir();
		}
		else
		{
			UE_LOGF(LogCatSchemaMigration, Error, "Could not resolve Metasound plugin content dir; pass -ContentPath=<dir>.");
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
	const TArray<FCatSpeakerSchema> Speakers = Metasound::DeserializeCatSpeakersFromJson(ContentPath);

	const int32 TotalRead = Discrete.Num() + Soundfield.Num() + Composite.Num();
	if (TotalRead == 0)
	{
		UE_LOGF(LogCatSchemaMigration, Error, "No CAT schema .json found under [%ls]. Nothing to migrate.", *ContentPath);
		return 1;
	}
	UE_LOGF(LogCatSchemaMigration, Display, "Read %d CAT schemas (%d discrete, %d soundfield, %d composite) and %d speakers from [%ls].",
		TotalRead, Discrete.Num(), Soundfield.Num(), Composite.Num(), Speakers.Num(), *ContentPath);
	if (Speakers.IsEmpty() && !Discrete.IsEmpty())
	{
		UE_LOGF(LogCatSchemaMigration, Error, "No CAT speaker list (Speakers.json) found under [%ls]; every discrete format would be rejected.", *ContentPath);
		return 1;
	}

	// 2. Create the package + asset.
	UPackage* Package = CreatePackage(*PackagePath);
	if (!Package)
	{
		UE_LOGF(LogCatSchemaMigration, Error, "Failed to create package [%ls].", *PackagePath);
		return 1;
	}

	const FName AssetName(*FPackageName::GetShortName(PackagePath));
	UCatChannelSchemaSet* Asset = NewObject<UCatChannelSchemaSet>(Package, AssetName, RF_Public | RF_Standalone);
	if (!Asset)
	{
		UE_LOGF(LogCatSchemaMigration, Error, "Failed to create UCatChannelSchemaSet [%ls].", *AssetName.ToString());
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
	Asset->Speakers.Reserve(Speakers.Num());
	for (const FCatSpeakerSchema& In : Speakers)
	{
		Asset->Speakers.Add(ToSpeakerEntry(In));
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
		UE_LOGF(LogCatSchemaMigration, Error, "Failed to save package [%ls].", *Filename);
		return 1;
	}

	UE_LOGF(LogCatSchemaMigration, Display, "Saved CAT schema asset to [%ls] (%d schemas).", *Filename, TotalRead);
	return 0;
}
