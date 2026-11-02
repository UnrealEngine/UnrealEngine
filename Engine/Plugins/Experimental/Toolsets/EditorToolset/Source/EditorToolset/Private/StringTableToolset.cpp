// Copyright Epic Games, Inc. All Rights Reserved.

#include "StringTableToolset.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Factories/StringTableFactory.h"
#include "HAL/FileManager.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Kismet/KismetStringTableLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Paths.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "ToolsetRegistry/AssetHelpers.h"

TArray<UObject*> UStringTableToolset::ImportFile(
	const FString& FolderPath, const FString& AssetName, const FString& SourceFile)
{
	if (!IFileManager::Get().FileExists(*SourceFile))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Source file not found: %s"), *SourceFile));
		return {};
	}
	const FString Ext = FPaths::GetExtension(SourceFile).ToLower();
	if (Ext != TEXT("csv"))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("StringTable import only supports \".csv\" files, got \".%s\"."), *Ext));
		return {};
	}

	UStringTable* StringTable = Create(FolderPath, AssetName);
	if (!StringTable)
	{
		return {};
	}
	const FName TableId = UKismetStringTableLibrary::GetTableId(StringTable);
	if (!UKismetStringTableLibrary::ImportTableFromCSVFile(TableId, SourceFile))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to import \"%s\" into StringTable \"%s/%s\"."),
			*SourceFile, *FolderPath, *AssetName));
		// Best-effort cleanup of the empty asset; never let a delete failure mask the
		// original import error above.
		if (GEditor)
		{
			if (UEditorAssetSubsystem* Eas = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>())
			{
				Eas->DeleteLoadedAsset(StringTable);
			}
		}
		return {};
	}
	return {StringTable};
}

UStringTable* UStringTableToolset::Create(const FString& FolderPath, const FString& AssetName)
{
	UStringTableFactory* Factory = NewObject<UStringTableFactory>();
	return Cast<UStringTable>(
		UE::ToolsetRegistry::CreateAsset(FolderPath, AssetName, UStringTable::StaticClass(), Factory));
}

FString UStringTableToolset::GetTableId(UStringTable* StringTable)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return FString();
	}
	return UKismetStringTableLibrary::GetTableId(StringTable).ToString();
}

FString UStringTableToolset::GetNamespace(UStringTable* StringTable)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return FString();
	}
	const FName TableId = UKismetStringTableLibrary::GetTableId(StringTable);
	return UKismetStringTableLibrary::GetTableNamespace(TableId);
}

TArray<FString> UStringTableToolset::ListKeys(UStringTable* StringTable)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return {};
	}
	const FName TableId = UKismetStringTableLibrary::GetTableId(StringTable);
	return UKismetStringTableLibrary::GetKeysFromStringTable(TableId);
}

FString UStringTableToolset::GetEntry(UStringTable* StringTable, const FString& Key)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return FString();
	}
	if (!RequireKeyExists(StringTable, Key))
	{
		return FString();
	}
	const FName TableId = UKismetStringTableLibrary::GetTableId(StringTable);
	return UKismetStringTableLibrary::GetTableEntrySourceString(TableId, Key);
}

void UStringTableToolset::SetEntry(UStringTable* StringTable, const FString& Key, const FString& Value)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return;
	}
	if (Key.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Key must not be empty."));
		return;
	}
	StringTable->Modify();
#if WITH_EDITORONLY_DATA
	StringTable->GetMutableStringTable()->SetSourceString(Key, Value, FString());
#else
	StringTable->GetMutableStringTable()->SetSourceString(Key, Value);
#endif
}

void UStringTableToolset::RemoveEntry(UStringTable* StringTable, const FString& Key)
{
	if (!StringTable)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StringTable must not be null."));
		return;
	}
	if (!RequireKeyExists(StringTable, Key))
	{
		return;
	}
	if (ListKeys(StringTable).Num() <= 1)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Cannot remove the last entry \"%s\" from a StringTable. The API does not support "
			"clearing all entries programmatically."), *Key));
		return;
	}
	StringTable->Modify();
	StringTable->GetMutableStringTable()->RemoveSourceString(Key);
}

FString UStringTableToolset::Diff(const FString& OldAssetPath, const FString& NewAssetPath)
{
	return UE::ToolsetRegistry::DiffAssets<UStringTable>(
		OldAssetPath, NewAssetPath, &UStringTableToolset::Canonicalize);
}

bool UStringTableToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}

bool UStringTableToolset::RequireKeyExists(UStringTable* StringTable, const FString& Key)
{
	// Uses the same case-sensitive FTextKey lookup as GetTableEntrySourceString.
	if (StringTable->GetStringTable()->FindEntry(Key))
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(
		FString::Printf(TEXT("Key \"%s\" does not exist in the string table."), *Key));
	return false;
}

TMap<FString, FString> UStringTableToolset::GetAllEntries(UStringTable* StringTable)
{
	TMap<FString, FString> Entries;
	const FName TableId = UKismetStringTableLibrary::GetTableId(StringTable);
	for (const FString& Key : UKismetStringTableLibrary::GetKeysFromStringTable(TableId))
	{
		Entries.Add(Key, UKismetStringTableLibrary::GetTableEntrySourceString(TableId, Key));
	}
	return Entries;
}

TSharedPtr<FJsonValue> UStringTableToolset::Canonicalize(UStringTable* StringTable)
{
	const TSharedRef<FJsonObject> Entries = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Entry : GetAllEntries(StringTable))
	{
		Entries->SetStringField(Entry.Key, Entry.Value);
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("entries"), Entries);
	return MakeShared<FJsonValueObject>(Root);
}
