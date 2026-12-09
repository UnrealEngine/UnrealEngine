// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigPythonKnowledgeProvider.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ControlRigAssetReference.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigKnowledgeAssets.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "KnowledgeBaseRegistry.h"
#include "Modules/ModuleManager.h"
#include "Rigs/RigModuleDefines.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

using UE::KnowledgeBase::FKnowledgeBaseEntry;
using UE::KnowledgeBase::FKnowledgeBaseRegistry;

const FName FControlRigPythonKnowledgeProvider::Alias(TEXT("controlrig.rigs.python"));
const TCHAR* const FControlRigPythonKnowledgeProvider::TargetPathSuffix = TEXT("_FromPython");

FControlRigPythonKnowledgeProvider::FControlRigPythonKnowledgeProvider()
{
	// Loaded on demand rather than looked up, so the subscription cannot be skipped by construction order.
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedHandle = AssetRegistry.OnAssetAdded().AddRaw(this, &FControlRigPythonKnowledgeProvider::OnAssetChanged);
	AssetUpdatedHandle = AssetRegistry.OnAssetUpdated().AddRaw(this, &FControlRigPythonKnowledgeProvider::OnAssetChanged);
	AssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddRaw(this, &FControlRigPythonKnowledgeProvider::OnAssetChanged);
	AssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddRaw(this, &FControlRigPythonKnowledgeProvider::OnAssetRenamed);
}

FControlRigPythonKnowledgeProvider::~FControlRigPythonKnowledgeProvider()
{
	// Null once the asset registry module has unloaded, which also dropped the subscriptions.
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetAdded().Remove(AssetAddedHandle);
		AssetRegistry->OnAssetUpdated().Remove(AssetUpdatedHandle);
		AssetRegistry->OnAssetRemoved().Remove(AssetRemovedHandle);
		AssetRegistry->OnAssetRenamed().Remove(AssetRenamedHandle);
	}
}

FString FControlRigPythonKnowledgeProvider::GetDescription() const
{
	return FString::Printf(TEXT(
		"Every Control Rig asset -- modular rigs, rig modules and graph-based rigs -- with the Python script that rebuilds it."
		" Search by name, rig type, category, keywords or description; a hit's id is the asset path. Scripts are not searched."
		" Fetch one entry for its full body: \"python\" is a complete script for the editor's Python, written by the rig's"
		" own editor, that creates the rig as a new asset at \"targetPath\" (the source's package name plus \"%s\"; change"
		" both before running it; a path already taken gets a numbered suffix, so read the new asset's path from the"
		" script's runtime_asset, or asset for a legacy rig) and rebuilds its hierarchy, variables, graphs, modules and module settings. Read it to"
		" learn how a rig is built, or adapt and run it to build one. A module's or graph rig's script holds its whole graph"
		" and can run to megabytes; to use a rig module in a modular rig, read controlrig.modules instead, and its \"guide\""
		" before adapting a script: these scripts replay a known-good rig, so they connect with validation off, and one of a"
		" rig still in the legacy format uses the legacy ControlRigBlueprintFactory. Assets a variant tag marks invalid (\"Outdated\") are left out."
		" Every entry is tagged \"control-rig\" and \"rig-type:modular-rig\", \"rig-type:rig-module\" or"
		" \"rig-type:independent-rig\"; rig modules also carry each segment of their category and each keyword, in lower case."),
		TargetPathSuffix);
}

void FControlRigPythonKnowledgeProvider::Build(TArray<FKnowledgeBaseEntry>& OutEntries)
{
	using namespace UE::ControlRigKnowledgeBase::Assets;

	bBuiltOffGameThread = !IsInGameThread();
	for (const FAssetData& Asset : GetControlRigAssets())
	{
		const TOptional<EControlRigType> ReadRigType = ReadControlRigType(Asset);
		if (!ReadRigType.IsSet())
		{
			continue;
		}
		const EControlRigType RigType = ReadRigType.GetValue();

		FKnowledgeBaseEntry& Entry = OutEntries.AddDefaulted_GetRef();
		Entry.Id = Asset.GetSoftObjectPath().ToString();
		Entry.Source = Entry.Id;

		const FString Name = Asset.AssetName.ToString();
		const TCHAR* const TypeName = RigTypeName(RigType);
		Entry.Tags.Add(TEXT("control-rig"));
		Entry.Tags.Add(FString(TEXT("rig-type:")) + TypeName);

		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("assetPath"), Entry.Id);
		Body->SetStringField(TEXT("name"), Name);
		Body->SetStringField(TEXT("rigType"), TypeName);

		FRigModuleSettings Settings;
		if (RigType == EControlRigType::RigModule && ReadRigModuleSettings(Asset, Settings))
		{
			AddLowerCaseTags(Settings.Category, TEXT("|/"), Entry.Tags);
			AddLowerCaseTags(Settings.Keywords, TEXT(",;"), Entry.Tags);
			Body->SetStringField(TEXT("category"), Settings.Category);
			Body->SetStringField(TEXT("keywords"), Settings.Keywords);
			Body->SetStringField(TEXT("description"), Settings.Description);
		}

		Entry.Summary = Settings.Description.IsEmpty()
			? FString::Printf(TEXT("%s: a %s."), *Name, TypeName)
			: FString::Printf(TEXT("%s (%s): %s"), *Name, TypeName, *Settings.Description);
		Entry.Body = JsonObjectToString(Body);
	}
}

bool FControlRigPythonKnowledgeProvider::LazyEnrichEntry(const FString& InEntryId, FKnowledgeBaseEntry& InOutEntry)
{
	using namespace UE::ControlRigKnowledgeBase::Assets;

	TSharedPtr<FJsonObject> Body;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InOutEntry.Body), Body) || !Body.IsValid())
	{
		return false;
	}

	FString Error;
	const FString Script = GenerateScript(InEntryId, Error);
	if (Script.IsEmpty())
	{
		Body->SetStringField(TEXT("pythonUnavailable"), Error);
	}
	else
	{
		Body->SetStringField(TEXT("targetPath"), FSoftObjectPath(InEntryId).GetLongPackageName() + TargetPathSuffix);
		Body->SetStringField(TEXT("python"), Script);
	}
	InOutEntry.Body = JsonObjectToString(Body.ToSharedRef());
	return true;
}

FString FControlRigPythonKnowledgeProvider::GenerateScript(const FString& InAssetPath, FString& OutError)
{
	if (!IsInGameThread())
	{
		OutError = TEXT("The script loads the rig asset, which happens on the game thread; read this entry from there.");
		return FString();
	}

	const FSoftObjectPath AssetPath(InAssetPath);
	const FControlRigAssetStrongReference AssetReference(AssetPath.TryLoad());
	IControlRigEditorAssetInterface* EditorAsset = Cast<IControlRigEditorAssetInterface>(AssetReference.GetEditorAsset());
	if (!EditorAsset)
	{
		OutError = FString::Printf(TEXT("%s did not load as an editable Control Rig asset."), *InAssetPath);
		return FString();
	}

	// BH-RULE: GeneratePythonContextCommands passes modular_rig and binds asset, hierarchy_controller, library and library_controller; GeneratePythonCommands writes a null preview mesh as None without dereferencing it.
	constexpr bool bCreateAsset = true;
	TArray<FString> Commands = EditorAsset->GeneratePythonContextCommands(AssetPath.GetLongPackageName() + TargetPathSuffix, bCreateAsset);
	Commands.Append(EditorAsset->GeneratePythonCommands());
	return FString::Join(Commands, TEXT("\n")) + TEXT("\n");
}

void FControlRigPythonKnowledgeProvider::OnAssetChanged(const FAssetData& InAssetData)
{
	// Scripts are generated per read, but a save can change the tags the list is built from (type, variant, settings).
	if (UE::ControlRigKnowledgeBase::Assets::ReadControlRigType(InAssetData).IsSet())
	{
		FKnowledgeBaseRegistry::Get().Invalidate(Alias);
	}
}

void FControlRigPythonKnowledgeProvider::OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	OnAssetChanged(InAssetData);
}
