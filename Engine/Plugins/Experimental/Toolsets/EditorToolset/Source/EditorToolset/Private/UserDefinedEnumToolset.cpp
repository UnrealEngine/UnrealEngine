// Copyright Epic Games, Inc. All Rights Reserved.

#include "UserDefinedEnumToolset.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/UserDefinedEnum.h"
#include "Factories/EnumFactory.h"
#include "IAssetTools.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

UUserDefinedEnum* UUserDefinedEnumToolset::Create(const FString& FolderPath, const FString& AssetName)
{
	if (FolderPath.IsEmpty() || AssetName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FolderPath and AssetName must not be empty."));
		return nullptr;
	}

	if (!UToolsetLibrary::ValidateAssetPath(FolderPath))
	{
		return nullptr;
	}

	const FTopLevelAssetPath AssetPath(FName(*(FolderPath / AssetName)), FName(*AssetName));
	const FSoftObjectPath ObjectPath(AssetPath);

	const FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	if (AssetRegistryModule.Get().GetAssetByObjectPath(ObjectPath).IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("An asset already exists at %s."), *ObjectPath.ToString()));
		return nullptr;
	}

	IAssetTools& AssetTools =
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	UEnumFactory* Factory = NewObject<UEnumFactory>();
	UObject* NewAsset =
		AssetTools.CreateAsset(AssetName, FolderPath, UUserDefinedEnum::StaticClass(), Factory);

	UUserDefinedEnum* Enum = Cast<UUserDefinedEnum>(NewAsset);
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to create user-defined enum at %s."), *ObjectPath.ToString()));
		return nullptr;
	}
	return Enum;
}

TArray<FUserDefinedEnumerator> UUserDefinedEnumToolset::GetEnumerators(UUserDefinedEnum* Enum)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return {};
	}

	const int32 Count = NumEnumerators(Enum);
	TArray<FUserDefinedEnumerator> Result;
	Result.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Result.Add(MakeEntry(Enum, Index));
	}
	return Result;
}

FUserDefinedEnumerator UUserDefinedEnumToolset::AddEnumerator(UUserDefinedEnum* Enum, const FString& DisplayName)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return {};
	}

	// AddNewEnumeratorForUserDefinedEnum is void, so confirm the enumerator was actually
	// appended (it silently no-ops, e.g. when the uint8 underlying type is already full)
	// before deriving an index from the result.
	const int32 CountBefore = NumEnumerators(Enum);
	FEnumEditorUtils::AddNewEnumeratorForUserDefinedEnum(Enum);
	if (NumEnumerators(Enum) != CountBefore + 1)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to add a new enumerator to the enum."));
		return {};
	}
	const int32 NewIndex = CountBefore;

	if (!DisplayName.IsEmpty())
	{
		if (!FEnumEditorUtils::SetEnumeratorDisplayName(Enum, NewIndex, FText::FromString(DisplayName)))
		{
			// Roll back the enumerator we just added so a rejected display name leaves the enum unchanged.
			FEnumEditorUtils::RemoveEnumeratorFromUserDefinedEnum(Enum, NewIndex);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("\"%s\" is not a valid display name; it must be non-empty and unique within the enum."),
				*DisplayName));
			return {};
		}
	}

	return MakeEntry(Enum, NewIndex);
}

void UUserDefinedEnumToolset::RemoveEnumerator(UUserDefinedEnum* Enum, int32 Index)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return;
	}

	const int32 Count = NumEnumerators(Enum);
	if (Index < 0 || Index >= Count)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Index %d is out of range; the enum has %d enumerators."), Index, Count));
		return;
	}

	FEnumEditorUtils::RemoveEnumeratorFromUserDefinedEnum(Enum, Index);
}

void UUserDefinedEnumToolset::SetDisplayName(UUserDefinedEnum* Enum, int32 Index, const FString& DisplayName)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return;
	}

	const int32 Count = NumEnumerators(Enum);
	if (Index < 0 || Index >= Count)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Index %d is out of range; the enum has %d enumerators."), Index, Count));
		return;
	}

	if (!FEnumEditorUtils::SetEnumeratorDisplayName(Enum, Index, FText::FromString(DisplayName)))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("\"%s\" is not a valid display name; it must be non-empty and unique within the enum."),
			*DisplayName));
		return;
	}
}

void UUserDefinedEnumToolset::MoveEnumerator(UUserDefinedEnum* Enum, int32 FromIndex, int32 ToIndex)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return;
	}

	const int32 Count = NumEnumerators(Enum);
	if (FromIndex < 0 || FromIndex >= Count || ToIndex < 0 || ToIndex >= Count)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Indices must be in range [0, %d); got FromIndex %d, ToIndex %d."),
			Count, FromIndex, ToIndex));
		return;
	}

	FEnumEditorUtils::MoveEnumeratorInUserDefinedEnum(Enum, FromIndex, ToIndex);
}

bool UUserDefinedEnumToolset::IsBitflags(UUserDefinedEnum* Enum)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return false;
	}

	return FEnumEditorUtils::IsEnumeratorBitflagsType(Enum);
}

void UUserDefinedEnumToolset::SetBitflags(UUserDefinedEnum* Enum, bool bEnabled)
{
	if (!Enum)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Enum must not be null."));
		return;
	}

	FEnumEditorUtils::SetEnumeratorBitflagsTypeState(Enum, bEnabled);
}

int32 UUserDefinedEnumToolset::NumEnumerators(const UUserDefinedEnum* Enum)
{
	// NumEnums() includes the implicit trailing _MAX entry, which is not user-authored.
	return Enum ? FMath::Max(0, Enum->NumEnums() - 1) : 0;
}

FUserDefinedEnumerator UUserDefinedEnumToolset::MakeEntry(const UUserDefinedEnum* Enum, int32 Index)
{
	FUserDefinedEnumerator Entry;
	Entry.Index = Index;
	Entry.Name = Enum->GetNameStringByIndex(Index);
	Entry.Value = Enum->GetValueByIndex(Index);
	Entry.DisplayName = Enum->GetDisplayNameTextByIndex(Index).ToString();
	return Entry;
}

bool UUserDefinedEnumToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
