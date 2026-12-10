// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestratorSpaceStore.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SourceControlHelpers.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

DEFINE_LOG_CATEGORY_STATIC(LogFeatureSpaceStore, Log, All);

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

namespace SpaceStorePrivate
{
	const TCHAR* const IdField = TEXT("id");
	const TCHAR* const NameField = TEXT("name");
	const TCHAR* const BasedOnField = TEXT("basedOn");
	const TCHAR* const ContentField = TEXT("content");
	const TCHAR* const LayoutField = TEXT("layout");
	const TCHAR* const OptionalField = TEXT("optional");
	const TCHAR* const ContextualField = TEXT("contextual");
	const TCHAR* const IconField = TEXT("icon");
	const TCHAR* const IconStyleField = TEXT("iconStyle");

	bool UsesSourceControl(EFeatureSpaceLocation Location)
	{
		return Location == EFeatureSpaceLocation::ProjectShared && ISourceControlModule::Get().IsEnabled();
	}

	/** Escapes every character outside [A-Za-z0-9._-], so each ID maps to its own file inside the directory. */
	FString MakeFileName(const FString& Id)
	{
		FString Name;
		for (const TCHAR Character : Id.StartsWith(TEXT("/")) ? Id.RightChop(1) : Id)
		{
			if (FChar::IsAlnum(Character) || Character == TEXT('.') || Character == TEXT('_') || Character == TEXT('-'))
			{
				Name.AppendChar(Character);
			}
			else if (Character == TEXT('/'))
			{
				Name.AppendChar(TEXT('+'));
			}
			else
			{
				Name.Appendf(TEXT("%%%04X"), static_cast<uint32>(Character));
			}
		}
		return Name + TEXT(".json");
	}

	TSet<FName> ReadNames(const FJsonObject& Object, const TCHAR* Field)
	{
		TSet<FName> Names;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.TryGetArrayField(Field, Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				FString Name;
				if (Value.IsValid() && Value->TryGetString(Name) && !Name.IsEmpty())
				{
					Names.Add(FName(*Name));
				}
			}
		}
		return Names;
	}

	TArray<TSharedPtr<FJsonValue>> WriteNames(const TSet<FName>& Names)
	{
		// Sorted for stable output.
		TArray<FString> Sorted;
		for (const FName Name : Names)
		{
			Sorted.Add(Name.ToString());
		}
		Sorted.Sort();

		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& Name : Sorted)
		{
			Values.Add(MakeShared<FJsonValueString>(Name));
		}
		return Values;
	}

	/** Reads the icon. Without a saved style, uses the first style that has the brush. */
	FSlateIcon ReadIcon(const FJsonObject& Content)
	{
		FString BrushName;
		if (!Content.TryGetStringField(IconField, BrushName) || BrushName.IsEmpty())
		{
			return FSlateIcon();
		}

		const FName Brush(*BrushName);
		FString StyleName;
		if (Content.TryGetStringField(IconStyleField, StyleName) && !StyleName.IsEmpty())
		{
			return FSlateIcon(FName(*StyleName), Brush);
		}

		FName FoundStyle;
		FSlateStyleRegistry::IterateAllStyles([&FoundStyle, Brush](const ISlateStyle& Style)
		{
			if (Style.GetOptionalBrush(Brush, nullptr, nullptr) != nullptr)
			{
				FoundStyle = Style.GetStyleSetName();
			}
			return FoundStyle.IsNone();
		});
		return FoundStyle.IsNone() ? FSlateIcon() : FSlateIcon(FoundStyle, Brush);
	}

	TSharedRef<FJsonObject> WriteSpace(const FFeatureSpaceDefinition& Space)
	{
		const TSharedRef<FJsonObject> Content = MakeShared<FJsonObject>();
		Content->SetObjectField(LayoutField, Space.Layout->ToJson());
		Content->SetArrayField(OptionalField, WriteNames(Space.OptionalTabs));
		Content->SetArrayField(ContextualField, WriteNames(Space.ContextualTabs));
		if (Space.Icon.IsSet())
		{
			Content->SetStringField(IconField, Space.Icon.GetStyleName().ToString());
			Content->SetStringField(IconStyleField, Space.Icon.GetStyleSetName().ToString());
		}

		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(IdField, Space.SpaceId.ToString());
		Object->SetStringField(NameField, Space.DisplayName.ToString());
		if (!Space.BasedOn.IsNone())
		{
			Object->SetStringField(BasedOnField, Space.BasedOn.ToString());
		}
		Object->SetObjectField(ContentField, Content);
		return Object;
	}

	TOptional<FFeatureSpaceDefinition> ReadSpace(const FString& Filename, EFeatureSpaceLocation Location)
	{
		FString Text;
		TSharedPtr<FJsonObject> Object;
		if (!FFileHelper::LoadFileToString(Text, *Filename) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) || !Object.IsValid())
		{
			UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' is not a space; skipped.", *Filename);
			return {};
		}

		FString Id;
		if (!Object->TryGetStringField(IdField, Id) || Id.IsEmpty())
		{
			Id = FPaths::GetBaseFilename(Filename);
		}

		const TSharedPtr<FJsonObject>* Content = nullptr;
		const TSharedPtr<FJsonObject>* LayoutJson = nullptr;
		const TSharedPtr<FTabManager::FLayout> Layout = Object->TryGetObjectField(ContentField, Content) && (*Content)->TryGetObjectField(LayoutField, LayoutJson)
			? FTabManager::FLayout::NewFromJson(*LayoutJson)
			: nullptr;
		if (!Layout.IsValid())
		{
			UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' holds no layout in the tab manager's JSON; skipped.", *Filename);
			return {};
		}

		FString Name;
		Object->TryGetStringField(NameField, Name);
		FString BasedOn;
		Object->TryGetStringField(BasedOnField, BasedOn);

		return FFeatureSpaceDefinition
		{
			.SpaceId = FName(*Id),
			.DisplayName = FText::FromString(Name.IsEmpty() ? Id : Name),
			// May be unset; pickers then show the icon of the space it is based on.
			.Icon = ReadIcon(**Content),
			.Layout = Layout,
			.OptionalTabs = ReadNames(**Content, OptionalField),
			.ContextualTabs = ReadNames(**Content, ContextualField),
			.Location = Location,
			.BasedOn = BasedOn.IsEmpty() ? NAME_None : FName(*BasedOn),
		};
	}

	/** Stores one key's spaces as one JSON file per space. */
	class FFileFeatureSpaceStore final : public IFeatureSpaceStore
	{
	public:
		explicit FFileFeatureSpaceStore(FName InKey)
			: Key(InKey)
		{
		}

		virtual FString WriteSpace(const FFeatureSpaceDefinition& Space) override
		{
			if (Space.Location == EFeatureSpaceLocation::BuiltIn)
			{
				return TEXT("A built-in space is registered by a feature, not saved; save it to User, ProjectLocal or ProjectShared.");
			}
			if (Space.SpaceId.IsNone())
			{
				return TEXT("The space has no ID.");
			}
			if (!Space.Layout.IsValid())
			{
				return TEXT("The space has no layout.");
			}

			FString Text;
			if (!FJsonSerializer::Serialize(SpaceStorePrivate::WriteSpace(Space), TJsonWriterFactory<>::Create(&Text)))
			{
				return TEXT("The space could not be written as JSON.");
			}

			const FString Directory = GetSpaceStoreDirectory(Key, Space.Location);
			const FString Filename = GetSpaceStoreFilename(Key, Space.SpaceId, Space.Location);
			IFileManager& FileManager = IFileManager::Get();
			FileManager.MakeDirectory(*Directory, true);

			const bool bExisted = FileManager.FileExists(*Filename);
			const bool bSourceControl = UsesSourceControl(Space.Location);
			if (bExisted && bSourceControl && !USourceControlHelpers::CheckOutOrAddFile(Filename, true))
			{
				UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' could not be checked out: %ls", *Filename, *USourceControlHelpers::LastErrorMsg().ToString());
			}

			if (!FFileHelper::SaveStringToFile(Text, *Filename))
			{
				return FString::Printf(TEXT("'%s' could not be written%s."), *Filename, FileManager.IsReadOnly(*Filename) ? TEXT(": it is read-only") : TEXT(""));
			}

			if (!bExisted && bSourceControl && !USourceControlHelpers::CheckOutOrAddFile(Filename, true))
			{
				UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' could not be marked for add: %ls", *Filename, *USourceControlHelpers::LastErrorMsg().ToString());
			}

			SpacesChanged.Broadcast();
			return FString();
		}

		virtual FString RemoveSpace(FName SpaceId, EFeatureSpaceLocation Location) override
		{
			if (Location == EFeatureSpaceLocation::BuiltIn)
			{
				return TEXT("A built-in space can't be removed; its feature registers it.");
			}

			const FString Filename = GetSpaceStoreFilename(Key, SpaceId, Location);
			IFileManager& FileManager = IFileManager::Get();
			if (SpaceId.IsNone() || !FileManager.FileExists(*Filename))
			{
				return FString();
			}

			if (UsesSourceControl(Location) && !USourceControlHelpers::MarkFileForDelete(Filename, true))
			{
				UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' could not be marked for delete: %ls", *Filename, *USourceControlHelpers::LastErrorMsg().ToString());
			}

			// MarkFileForDelete leaves the file when it was only added or source control is off.
			if (FileManager.FileExists(*Filename) && !FileManager.Delete(*Filename, false, true))
			{
				return FString::Printf(TEXT("'%s' could not be deleted."), *Filename);
			}

			SpacesChanged.Broadcast();
			return FString();
		}

		virtual TArray<FFeatureSpaceDefinition> ReadSpaces() const override
		{
			TArray<FFeatureSpaceDefinition> Spaces;
			for (const EFeatureSpaceLocation Location : SaveLocations)
			{
				const FString Directory = GetSpaceStoreDirectory(Key, Location);
				TArray<FString> Filenames;
				IFileManager::Get().FindFiles(Filenames, *Directory, TEXT("json"));
				Filenames.Sort();

				for (const FString& Filename : Filenames)
				{
					if (TOptional<FFeatureSpaceDefinition> Space = ReadSpace(Directory / Filename, Location))
					{
						if (Spaces.ContainsByPredicate([&Space](const FFeatureSpaceDefinition& Other) { return Other.GetRef() == Space->GetRef(); }))
						{
							UE_LOGF(LogFeatureSpaceStore, Warning, "'%ls' is a second space '%ls'; skipped.", *(Directory / Filename), *Space->SpaceId.ToString());
							continue;
						}
						Spaces.Add(MoveTemp(*Space));
					}
				}
			}
			return Spaces;
		}

		virtual FSimpleMulticastDelegate* OnSpacesChanged() override
		{
			return &SpacesChanged;
		}

	private:
		FName Key;
		FSimpleMulticastDelegate SpacesChanged;
	};
}

FString GetSpaceStoreDirectory(FName Key, EFeatureSpaceLocation Location)
{
	FString Root;
	switch (Location)
	{
	case EFeatureSpaceLocation::User:
		Root = FPaths::GetProductUserSettingsDir();
		break;
	case EFeatureSpaceLocation::ProjectLocal:
		Root = FPaths::ProjectSavedDir();
		break;
	case EFeatureSpaceLocation::ProjectShared:
		Root = FPaths::ProjectConfigDir();
		break;
	default:
		return FString();
	}
	return FPaths::ConvertRelativePathToFull(Root / TEXT("Editor") / TEXT("FeatureSpaces") / Key.ToString());
}

FString GetSpaceStoreFilename(FName Key, FName SpaceId, EFeatureSpaceLocation Location)
{
	const FString Directory = GetSpaceStoreDirectory(Key, Location);
	return Directory.IsEmpty() ? FString() : Directory / SpaceStorePrivate::MakeFileName(SpaceId.ToString());
}

TSharedPtr<IFeatureSpaceStore> GetFileSpaceStore(FName Key)
{
	if (Key.IsNone())
	{
		return nullptr;
	}

	// One store per key, shared by every caller.
	static TMap<FName, TSharedRef<IFeatureSpaceStore>> StoresByKey;
	if (const TSharedRef<IFeatureSpaceStore>* Found = StoresByKey.Find(Key))
	{
		return *Found;
	}
	return StoresByKey.Add(Key, MakeShared<SpaceStorePrivate::FFileFeatureSpaceStore>(Key));
}

}
