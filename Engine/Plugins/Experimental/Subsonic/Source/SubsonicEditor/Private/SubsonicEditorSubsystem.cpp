// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEditorSubsystem.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Modules/ModuleManager.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicEditorUserSettings.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/UObjectIterator.h"


namespace UE::Subsonic
{
	namespace SubsonicEditorSubsystemPrivate
	{
		bool EntriesEqual(const FSubsonicCollectionRegistryEntry& Left, const FSubsonicCollectionRegistryEntry& Right)
		{
			return Left.LocalEvents == Right.LocalEvents && Left.Parents == Right.Parents;
		}
	} // namespace SubsonicEditorSubsystemPrivate

	void USubsonicEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		RebuildActionStructChildCache();

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.OnAssetAdded().AddUObject(this, &USubsonicEditorSubsystem::HandleAssetAdded);
		AssetRegistry.OnAssetRemoved().AddUObject(this, &USubsonicEditorSubsystem::HandleAssetRemoved);
		AssetRegistry.OnAssetUpdatedOnDisk().AddUObject(this, &USubsonicEditorSubsystem::HandleAssetUpdatedOnDisk);
		AssetRegistry.OnAssetRenamed().AddUObject(this, &USubsonicEditorSubsystem::HandleAssetRenamed);

		// The initial asset discovery may still be running; defer the first scan until it completes,
		// otherwise scan immediately. The live delegates above keep the registry current afterwards.
		if (AssetRegistry.IsLoadingAssets())
		{
			AssetRegistry.OnFilesLoaded().AddUObject(this, &USubsonicEditorSubsystem::HandleFilesLoaded);
		}
		else
		{
			RefreshCollectionRegistry();
			ReconcileFavorites();
		}
	}

	void USubsonicEditorSubsystem::Deinitialize()
	{
		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			AssetRegistry->OnAssetAdded().RemoveAll(this);
			AssetRegistry->OnAssetRemoved().RemoveAll(this);
			AssetRegistry->OnAssetUpdatedOnDisk().RemoveAll(this);
			AssetRegistry->OnAssetRenamed().RemoveAll(this);
			AssetRegistry->OnFilesLoaded().RemoveAll(this);
		}

		Super::Deinitialize();
	}

	void USubsonicEditorSubsystem::RebuildActionStructChildCache()
	{
		using namespace UE::Subsonic::Core;

		ActionStructs.Empty();
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			if (UScriptStruct* Struct = *It)
			{
				if (Struct->IsChildOf(FSubsonicEventActionBase::StaticStruct()))
				{
					ActionStructs.Add(TWeakObjectPtr<UScriptStruct>(Struct));
				}
			}
		}

		// Present actions alphabetically by display name -- the label shown in the action picker and the
		// add-action menu -- so the ordering is stable rather than reflection-iteration order.
		ActionStructs.Sort([](const TWeakObjectPtr<const UScriptStruct>& Left, const TWeakObjectPtr<const UScriptStruct>& Right)
		{
			const UScriptStruct* LeftStruct = Left.Get();
			const UScriptStruct* RightStruct = Right.Get();
			if (LeftStruct == nullptr)
			{
				return false;
			}
			if (RightStruct == nullptr)
			{
				return true;
			}
			return LeftStruct->GetDisplayNameText().ToString().Compare(RightStruct->GetDisplayNameText().ToString(), ESearchCase::IgnoreCase) < 0;
		});
	}

	void USubsonicEditorSubsystem::ForEachActionStruct(TFunctionRef<void(const UScriptStruct& Struct)> StructIter) const
	{
		for (const TWeakObjectPtr<const UScriptStruct>& Class : ActionStructs)
		{
			if (const UScriptStruct* Struct = Class.Get())
			{
				StructIter(*Struct);
			}
		}
	}

	void USubsonicEditorSubsystem::ForEachCollection(TFunctionRef<void(const FSoftObjectPath&, const FSubsonicCollectionRegistryEntry&)> Func) const
	{
		for (const TPair<FSoftObjectPath, FSubsonicCollectionRegistryEntry>& CollectionEntry : CollectionsByPath)
		{
			Func(CollectionEntry.Key, CollectionEntry.Value);
		}
	}

	const FSubsonicCollectionRegistryEntry* USubsonicEditorSubsystem::FindCollection(const FSoftObjectPath& Collection) const
	{
		return CollectionsByPath.Find(Collection);
	}

	void USubsonicEditorSubsystem::UpdateCollection(const USubsonicEventCollection& Collection)
	{
		const FSoftObjectPath CollectionPath(&Collection);

		FSubsonicCollectionRegistryEntry Entry;
		BuildEntryFromCollection(Collection, Entry);

		bool bChanged = false;
		if (!Entry.LocalEvents.IsEmpty() || !Entry.Parents.IsEmpty())
		{
			const FSubsonicCollectionRegistryEntry* Existing = CollectionsByPath.Find(CollectionPath);
			bChanged = (Existing == nullptr) || !SubsonicEditorSubsystemPrivate::EntriesEqual(*Existing, Entry);
			if (bChanged)
			{
				CollectionsByPath.Add(CollectionPath, MoveTemp(Entry));
			}
		}
		else
		{
			bChanged = CollectionsByPath.Remove(CollectionPath) > 0;
		}

		if (bChanged)
		{
			OnCollectionRegistryChanged.Broadcast();
		}
	}

	FSimpleMulticastDelegate& USubsonicEditorSubsystem::GetOnCollectionRegistryChangedDelegate()
	{
		return OnCollectionRegistryChanged;
	}

	void USubsonicEditorSubsystem::ForEachFavorite(TFunctionRef<void(const FSoftObjectPath&, FName)> Func) const
	{
		const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>();
		for (const FSubsonicEventFavorite& Favorite : Settings->FavoriteEvents)
		{
			Func(Favorite.Collection, Favorite.EventName);
		}
	}

	bool USubsonicEditorSubsystem::IsEventFavorited(const FSoftObjectPath& Collection, FName EventName) const
	{
		const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>();
		return Settings->FavoriteEvents.ContainsByPredicate([&Collection, EventName](const FSubsonicEventFavorite& Favorite)
		{
			return Favorite.Collection == Collection && Favorite.EventName == EventName;
		});
	}

	void USubsonicEditorSubsystem::ToggleEventFavorite(const FSoftObjectPath& Collection, FName EventName)
	{
		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		const int32 RemovedCount = Settings->FavoriteEvents.RemoveAll([&Collection, EventName](const FSubsonicEventFavorite& Favorite)
		{
			return Favorite.Collection == Collection && Favorite.EventName == EventName;
		});

		if (RemovedCount == 0)
		{
			FSubsonicEventFavorite NewFavorite;
			NewFavorite.Collection = Collection;
			NewFavorite.EventName = EventName;
			Settings->FavoriteEvents.Add(MoveTemp(NewFavorite));
		}

		Settings->SaveConfig();
		OnFavoritesChanged.Broadcast();
	}

	void USubsonicEditorSubsystem::RemoveFavorite(const FSoftObjectPath& Collection, FName EventName)
	{
		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		const int32 RemovedCount = Settings->FavoriteEvents.RemoveAll([&Collection, EventName](const FSubsonicEventFavorite& Favorite)
		{
			return Favorite.Collection == Collection && Favorite.EventName == EventName;
		});

		if (RemovedCount > 0)
		{
			Settings->SaveConfig();
			OnFavoritesChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::RenameFavorite(const FSoftObjectPath& Collection, FName OldEventName, FName NewEventName)
	{
		if (OldEventName == NewEventName)
		{
			return;
		}

		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		bool bChanged = false;
		for (FSubsonicEventFavorite& Favorite : Settings->FavoriteEvents)
		{
			if (Favorite.Collection == Collection && Favorite.EventName == OldEventName)
			{
				Favorite.EventName = NewEventName;
				bChanged = true;
			}
		}

		if (bChanged)
		{
			Settings->SaveConfig();
			OnFavoritesChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::RemoveFavoritesForCollection(const FSoftObjectPath& Collection)
	{
		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		const int32 RemovedCount = Settings->FavoriteEvents.RemoveAll([&Collection](const FSubsonicEventFavorite& Favorite)
		{
			return Favorite.Collection == Collection;
		});

		if (RemovedCount > 0)
		{
			Settings->SaveConfig();
			OnFavoritesChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::RemapFavoriteCollection(const FSoftObjectPath& OldPath, const FSoftObjectPath& NewPath)
	{
		if (OldPath == NewPath)
		{
			return;
		}

		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		bool bChanged = false;
		for (FSubsonicEventFavorite& Favorite : Settings->FavoriteEvents)
		{
			if (Favorite.Collection == OldPath)
			{
				Favorite.Collection = NewPath;
				bChanged = true;
			}
		}

		if (bChanged)
		{
			Settings->SaveConfig();
			OnFavoritesChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::ReconcileFavorites()
	{
		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		const int32 RemovedCount = Settings->FavoriteEvents.RemoveAll([this](const FSubsonicEventFavorite& Favorite)
		{
			const FSubsonicCollectionRegistryEntry* Entry = CollectionsByPath.Find(Favorite.Collection);
			return (Entry == nullptr) || !Entry->LocalEvents.Contains(Favorite.EventName);
		});

		if (RemovedCount > 0)
		{
			Settings->SaveConfig();
			OnFavoritesChanged.Broadcast();
		}
	}

	FSimpleMulticastDelegate& USubsonicEditorSubsystem::GetOnFavoritesChangedDelegate()
	{
		return OnFavoritesChanged;
	}

	void USubsonicEditorSubsystem::RefreshCollectionRegistry()
	{
		CollectionsByPath.Reset();

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.ClassPaths.Add(USubsonicEventCollection::StaticClass()->GetClassPathName());

		TArray<FAssetData> CollectionAssets;
		AssetRegistry.GetAssets(Filter, CollectionAssets);
		for (const FAssetData& AssetData : CollectionAssets)
		{
			FSubsonicCollectionRegistryEntry Entry;
			if (ReadCollectionFromAssetData(AssetData, Entry) && (!Entry.LocalEvents.IsEmpty() || !Entry.Parents.IsEmpty()))
			{
				CollectionsByPath.Add(AssetData.GetSoftObjectPath(), MoveTemp(Entry));
			}
		}

		OnCollectionRegistryChanged.Broadcast();
	}

	void USubsonicEditorSubsystem::BuildEntryFromCollection(const USubsonicEventCollection& Collection, FSubsonicCollectionRegistryEntry& OutEntry) const
	{
		OutEntry = FSubsonicCollectionRegistryEntry();

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		Definition.GetEvents().GetKeys(OutEntry.LocalEvents);
		OutEntry.LocalEvents.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		Definition.IterateReferencedCollectionObjects([&OutEntry](UObject& ReferenceObject)
		{
			OutEntry.Parents.Add(FSoftObjectPath(&ReferenceObject));
		});
		OutEntry.Parents.Sort([](const FSoftObjectPath& Left, const FSoftObjectPath& Right) { return Left.ToString() < Right.ToString(); });
	}

	bool USubsonicEditorSubsystem::ApplyAssetData(const FAssetData& AssetData)
	{
		if (AssetData.AssetClassPath != USubsonicEventCollection::StaticClass()->GetClassPathName())
		{
			return false;
		}

		const FSoftObjectPath CollectionPath = AssetData.GetSoftObjectPath();
		FSubsonicCollectionRegistryEntry Entry;
		ReadCollectionFromAssetData(AssetData, Entry);

		if (!Entry.LocalEvents.IsEmpty() || !Entry.Parents.IsEmpty())
		{
			// Skip the broadcast when the decoded tag matches what is already stored: a save that only
			// changed action contents (not the event-name / parent set) leaves this entry identical.
			const FSubsonicCollectionRegistryEntry* Existing = CollectionsByPath.Find(CollectionPath);
			if (Existing != nullptr && SubsonicEditorSubsystemPrivate::EntriesEqual(*Existing, Entry))
			{
				return false;
			}

			CollectionsByPath.Add(CollectionPath, MoveTemp(Entry));
			return true;
		}

		return CollectionsByPath.Remove(CollectionPath) > 0;
	}

	bool USubsonicEditorSubsystem::ReadCollectionFromAssetData(const FAssetData& AssetData, FSubsonicCollectionRegistryEntry& OutEntry) const
	{
		OutEntry = FSubsonicCollectionRegistryEntry();
		if (AssetData.AssetClassPath != USubsonicEventCollection::StaticClass()->GetClassPathName())
		{
			return false;
		}

		FString TagValue;
		if (!AssetData.GetTagValue(Core::CollectionAssetTags::TagName_EventInfo, TagValue))
		{
			return false;
		}

		Core::CollectionAssetTags::FCollectionEventInfoAssetTag Payload;
		Core::CollectionAssetTags::DecodeCollectionGraph(TagValue, Payload);
		OutEntry.LocalEvents = MoveTemp(Payload.LocalEvents);
		OutEntry.Parents = MoveTemp(Payload.Parents);
		return true;
	}

	void USubsonicEditorSubsystem::HandleAssetAdded(const FAssetData& AssetData)
	{
		if (ApplyAssetData(AssetData))
		{
			OnCollectionRegistryChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::HandleAssetUpdatedOnDisk(const FAssetData& AssetData)
	{
		if (ApplyAssetData(AssetData))
		{
			OnCollectionRegistryChanged.Broadcast();
		}
	}

	void USubsonicEditorSubsystem::HandleAssetRemoved(const FAssetData& AssetData)
	{
		if (AssetData.AssetClassPath != USubsonicEventCollection::StaticClass()->GetClassPathName())
		{
			return;
		}

		const FSoftObjectPath CollectionPath = AssetData.GetSoftObjectPath();
		if (CollectionsByPath.Remove(CollectionPath) > 0)
		{
			OnCollectionRegistryChanged.Broadcast();
		}

		RemoveFavoritesForCollection(CollectionPath);
	}

	void USubsonicEditorSubsystem::HandleAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath)
	{
		const bool bIsCollection = AssetData.AssetClassPath == USubsonicEventCollection::StaticClass()->GetClassPathName();
		const FSoftObjectPath OldPath(OldObjectPath);

		bool bChanged = CollectionsByPath.Remove(OldPath) > 0;
		bChanged |= ApplyAssetData(AssetData);
		if (bChanged)
		{
			OnCollectionRegistryChanged.Broadcast();
		}

		if (bIsCollection)
		{
			RemapFavoriteCollection(OldPath, AssetData.GetSoftObjectPath());
		}
	}

	void USubsonicEditorSubsystem::HandleFilesLoaded()
	{
		RefreshCollectionRegistry();
		ReconcileFavorites();
	}
} // namespace UE::Subsonic
