// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEditorSubsystem.h"

#include "Algo/AnyOf.h"
#include "Algo/Compare.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/AudioComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Misc/TransactionObjectEvent.h"
#include "Modules/ModuleManager.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEditorUserSettings.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionBrowserPreview.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicSoundContainerPreview.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"


namespace UE::Subsonic
{
	namespace SubsonicEditorSubsystemPrivate
	{
		bool EntriesEqual(const FSubsonicCollectionRegistryEntry& Left, const FSubsonicCollectionRegistryEntry& Right)
		{
			// Tags also compare by case, which FName equality ignores, so a tag saved with new capitals replaces the
			// spelling the tag menu offers.
			const auto IsSameSpelling = [](FName A, FName B)
			{
				return A.IsEqual(B, ENameCase::CaseSensitive);
			};
			return Left.LocalEvents == Right.LocalEvents
				&& Left.LocalParameters == Right.LocalParameters
				&& Left.Parents == Right.Parents
				&& Algo::Compare(Left.AudioHandleTags, Right.AudioHandleTags, IsSameSpelling);
		}

		bool IsEntryEmpty(const FSubsonicCollectionRegistryEntry& Entry)
		{
			return Entry.LocalEvents.IsEmpty() && Entry.LocalParameters.IsEmpty() && Entry.Parents.IsEmpty() && Entry.AudioHandleTags.IsEmpty();
		}

		const FProperty* GetContainerLeafProperty(const FProperty* Property)
		{
			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				return ArrayProperty->Inner;
			}
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				return SetProperty->ElementProp;
			}
			if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				return MapProperty->ValueProp;
			}

			return Property;
		}

		// Recurses through the given struct's properties and collects all
		// bindable class types to be surfaced as user-selectable types.
		void CollectBindableObjectClasses(const UStruct* Struct, TSet<const UStruct*>& VisitedStructs, TSet<TWeakObjectPtr<const UClass>>& OutClasses)
		{
			if (Struct == nullptr)
			{
				return;
			}

			bool bAlreadyVisited = false;
			VisitedStructs.Add(Struct, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				return;
			}

			for (TFieldIterator<FProperty> PropertyIterator(Struct); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* Property = *PropertyIterator;
				if (Property->HasMetaData(TEXT("NoBinding")))
				{
					continue;
				}

				const FProperty* LeafProperty = GetContainerLeafProperty(Property);

				// A class reference constrains which class may be assigned, not which object, so it
				// names no bindable object type. Tested ahead of FObjectPropertyBase, which both class
				// property types derive from while reporting PropertyClass as the class-of-class rather
				// than the constrained class.
				if (CastField<FClassProperty>(LeafProperty) != nullptr || CastField<FSoftClassProperty>(LeafProperty) != nullptr)
				{
					continue;
				}

				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(LeafProperty))
				{
					const UClass* ObjectClass = ObjectProperty->PropertyClass;
					if (ObjectClass != nullptr && ObjectClass != UObject::StaticClass())
					{
						OutClasses.Add(ObjectClass);
					}
				}
				else if (const FStructProperty* StructProperty = CastField<FStructProperty>(LeafProperty))
				{
					CollectBindableObjectClasses(StructProperty->Struct, VisitedStructs, OutClasses);
				}
			}
		}

		// Collects the class of every object member of Struct, bindable or not, through nested UStructs, containers and
		// instanced UStructs. An instanced UStruct member may hold any UStruct deriving from its BaseStruct, so each of
		// NativeStructs that does is walked too.
		void CollectObjectClasses(const UStruct* Struct, TConstArrayView<const UScriptStruct*> NativeStructs, TSet<const UStruct*>& VisitedStructs, TSet<TWeakObjectPtr<const UClass>>& OutClasses)
		{
			if (Struct == nullptr)
			{
				return;
			}

			bool bAlreadyVisited = false;
			VisitedStructs.Add(Struct, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				return;
			}

			static const FName BaseStructName = "BaseStruct";
			for (TFieldIterator<FProperty> PropertyIterator(Struct); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* Property = *PropertyIterator;
				const FProperty* LeafProperty = GetContainerLeafProperty(Property);

				// A class reference names no object type (see CollectBindableObjectClasses).
				if (CastField<FClassProperty>(LeafProperty) != nullptr || CastField<FSoftClassProperty>(LeafProperty) != nullptr)
				{
					continue;
				}

				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(LeafProperty))
				{
					const UClass* ObjectClass = ObjectProperty->PropertyClass;
					if (ObjectClass != nullptr && ObjectClass != UObject::StaticClass())
					{
						OutClasses.Add(ObjectClass);
					}
				}
				else if (const FStructProperty* StructProperty = CastField<FStructProperty>(LeafProperty))
				{
					if (StructProperty->Struct != TBaseStructure<FInstancedStruct>::Get())
					{
						CollectObjectClasses(StructProperty->Struct, NativeStructs, VisitedStructs, OutClasses);
						continue;
					}

					// A container of instanced UStructs, such as Modify Sound's Modifiers, keeps BaseStruct on the
					// container's property rather than its element's.
					const FString& BaseStructPath = Property->GetMetaData(BaseStructName);
					const UScriptStruct* BaseStruct = BaseStructPath.IsEmpty() ? nullptr : FindObject<UScriptStruct>(nullptr, *BaseStructPath);
					if (BaseStruct == nullptr)
					{
						continue;
					}

					for (const UScriptStruct* NativeStruct : NativeStructs)
					{
						if (NativeStruct->IsChildOf(BaseStruct))
						{
							CollectObjectClasses(NativeStruct, NativeStructs, VisitedStructs, OutClasses);
						}
					}
				}
			}
		}

		// Whether CandidateClass is, or derives from, one of Classes.
		bool IsChildOfAny(const UClass& CandidateClass, const TSet<TWeakObjectPtr<const UClass>>& Classes)
		{
			return Algo::AnyOf(Classes, [&CandidateClass](const TWeakObjectPtr<const UClass>& DeclaredClass)
			{
				const UClass* Declared = DeclaredClass.Get();
				return Declared != nullptr && CandidateClass.IsChildOf(Declared);
			});
		}

		// Whether Candidate is Edited or inherits from it, so an edit to Edited can move what Candidate shows.
		bool IsSelfOrDescendant(const USubsonicEventCollection& Candidate, const USubsonicEventCollection& Edited)
		{
			if (&Candidate == &Edited)
			{
				return true;
			}
			const TArray<const Core::FSubsonicEventCollectionDefinition*> Ancestors = Candidate.GetDefinition().GetEffectiveAncestors();
			return Ancestors.Contains(&Edited.GetDefinition());
		}
	} // namespace SubsonicEditorSubsystemPrivate

	void USubsonicEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);

		FModuleManager::Get().OnModulesChanged().AddUObject(this, &USubsonicEditorSubsystem::HandleModulesChanged);
		FCoreUObjectDelegates::OnObjectTransacted.AddUObject(this, &USubsonicEditorSubsystem::HandleObjectTransacted);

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
		FModuleManager::Get().OnModulesChanged().RemoveAll(this);
		FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);

		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			AssetRegistry->OnAssetAdded().RemoveAll(this);
			AssetRegistry->OnAssetRemoved().RemoveAll(this);
			AssetRegistry->OnAssetUpdatedOnDisk().RemoveAll(this);
			AssetRegistry->OnAssetRenamed().RemoveAll(this);
			AssetRegistry->OnFilesLoaded().RemoveAll(this);
		}

		SoundContainerPreview.Reset();
		EventCollectionBrowserPreview.Reset();

		Super::Deinitialize();
	}

	int32 USubsonicEditorSubsystem::PlaySoundContainerPreview(const FSoundContainer& Sounds, int32 EntryIndex)
	{
		// One preview plays at a time across the editor, so the editor's own, as the Content Browser plays a sound, stops.
		UAudioComponent* EditorPreview = GEditor ? GEditor->GetPreviewAudioComponent() : nullptr;
		if (EditorPreview && EditorPreview->IsPlaying())
		{
			EditorPreview->Stop();
		}
		StopEventCollectionPreview();

		if (!SoundContainerPreview.IsValid())
		{
			SoundContainerPreview = MakeShared<Editor::FSoundContainerPreview>();
		}
		return SoundContainerPreview->Play(Sounds, EntryIndex);
	}

	void USubsonicEditorSubsystem::StopSoundContainerPreview()
	{
		if (SoundContainerPreview.IsValid())
		{
			SoundContainerPreview->Stop();
		}
	}

	bool USubsonicEditorSubsystem::IsSoundContainerPreviewPlaying(int32 PreviewId) const
	{
		return SoundContainerPreview.IsValid() && SoundContainerPreview->IsPlaying(PreviewId);
	}

	void USubsonicEditorSubsystem::UpdateSoundContainerPreview(int32 PreviewId, const FSoundContainer& Sounds)
	{
		if (SoundContainerPreview.IsValid())
		{
			SoundContainerPreview->Update(PreviewId, Sounds);
		}
	}

	bool USubsonicEditorSubsystem::PlayEventCollectionPreview(USubsonicEventCollection* Collection)
	{
		if (!Collection)
		{
			return false;
		}

		StopSoundContainerPreview();

		if (!EventCollectionBrowserPreview.IsValid())
		{
			EventCollectionBrowserPreview = MakeShared<Editor::FEventCollectionBrowserPreview>();
		}
		return EventCollectionBrowserPreview->Play(*Collection);
	}

	void USubsonicEditorSubsystem::StopEventCollectionPreview()
	{
		if (EventCollectionBrowserPreview.IsValid())
		{
			EventCollectionBrowserPreview->Stop();
		}
	}

	bool USubsonicEditorSubsystem::IsEventCollectionPreviewPlaying(const USubsonicEventCollection* Collection) const
	{
		return Collection && IsEventCollectionPreviewPlayingAt(FSoftObjectPath(Collection));
	}

	bool USubsonicEditorSubsystem::IsEventCollectionPreviewPlayingAt(const FSoftObjectPath& CollectionPath) const
	{
		return EventCollectionBrowserPreview.IsValid() && EventCollectionBrowserPreview->IsPlaying(CollectionPath);
	}

	void USubsonicEditorSubsystem::ForEachActionStruct(TFunctionRef<void(const UScriptStruct& Struct)> StructIter) const
	{
		RebuildActionStructCache();

		// Iterated by value. A visitor may load a module and re-enter, and the rescan that follows
		// reallocates the array the loop would otherwise still be walking.
		const TArray<TWeakObjectPtr<const UScriptStruct>> ActionStructsSnapshot = ActionStructs;
		for (const TWeakObjectPtr<const UScriptStruct>& ActionStruct : ActionStructsSnapshot)
		{
			if (const UScriptStruct* Struct = ActionStruct.Get())
			{
				StructIter(*Struct);
			}
		}
	}

	bool USubsonicEditorSubsystem::IsActionBindableObjectClass(const UClass* CandidateClass) const
	{
		if (CandidateClass)
		{
			RebuildActionStructCache();
			return SubsonicEditorSubsystemPrivate::IsChildOfAny(*CandidateClass, ActionBindableObjectClasses);
		}

		return false;
	}

	bool USubsonicEditorSubsystem::IsActionObjectClass(const UClass* CandidateClass) const
	{
		if (CandidateClass)
		{
			RebuildActionStructCache();
			return SubsonicEditorSubsystemPrivate::IsChildOfAny(*CandidateClass, ActionObjectClasses);
		}

		return false;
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
		if (!SubsonicEditorSubsystemPrivate::IsEntryEmpty(Entry))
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

	USubsonicEditorSubsystem::FOnCollectionEdited& USubsonicEditorSubsystem::GetOnCollectionEditedDelegate()
	{
		return OnCollectionEdited;
	}

	void USubsonicEditorSubsystem::SetSelection(const Editor::FEventCollectionEditor& Editor, const USubsonicEventCollection& Collection, const Core::FActionHandle& Selection)
	{
		FEditorSelection* Entry = EditorSelections.FindByPredicate([&Editor](const FEditorSelection& Candidate) { return Candidate.Editor == &Editor; });
		if (!Entry)
		{
			Entry = &EditorSelections.AddDefaulted_GetRef();
			Entry->Editor = &Editor;
		}
		Entry->Collection = &Collection;
		Entry->Snapshot = { .Selection = Selection };
	}

	Core::FActionHandle USubsonicEditorSubsystem::GetSelection(const Editor::FEventCollectionEditor& Editor) const
	{
		const FEditorSelection* Entry = EditorSelections.FindByPredicate([&Editor](const FEditorSelection& Candidate) { return Candidate.Editor == &Editor; });
		return Entry ? Entry->Snapshot.Selection : Core::FActionHandle();
	}

	void USubsonicEditorSubsystem::RemoveSelection(const Editor::FEventCollectionEditor& Editor)
	{
		EditorSelections.RemoveAll([&Editor](const FEditorSelection& Candidate) { return Candidate.Editor == &Editor; });
	}

	void USubsonicEditorSubsystem::BeginCollectionEdit(const USubsonicEventCollection& Collection)
	{
		using namespace SubsonicEditorSubsystemPrivate;

		for (FEditorSelection& Entry : EditorSelections)
		{
			const USubsonicEventCollection* SelectedCollection = Entry.Collection.Get();
			if (SelectedCollection && IsSelfOrDescendant(*SelectedCollection, Collection))
			{
				Entry.Snapshot = Editor::SnapshotSelection(SelectedCollection->GetDefinition(), Entry.Snapshot.Selection);
			}
		}
	}

	void USubsonicEditorSubsystem::EndCollectionEdit(const USubsonicEventCollection& Collection)
	{
		using namespace SubsonicEditorSubsystemPrivate;

		for (FEditorSelection& Entry : EditorSelections)
		{
			const USubsonicEventCollection* SelectedCollection = Entry.Collection.Get();
			if (SelectedCollection && IsSelfOrDescendant(*SelectedCollection, Collection))
			{
				const Core::FActionHandle Selection = Editor::ResolveSelection(SelectedCollection->GetDefinition(), Entry.Snapshot);
				Entry.Snapshot = { .Selection = Selection };
			}
		}
	}

	void USubsonicEditorSubsystem::HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent)
	{
		if (TransactionEvent.GetEventType() != ETransactionObjectEventType::UndoRedo)
		{
			return;
		}

		const USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(Object);
		if (!Collection || !Collection->IsAsset())
		{
			return;
		}

		UpdateCollection(*Collection);

		// Until the registry is populated it is partial, and reconciling against it would drop valid favorites.
		if (!bIsCollectionRegistryPopulated || bIsFavoritesReconcilePending)
		{
			return;
		}

		// Deferred to the next tick: an undo restores its collections one notification at a time, and reconciling after
		// the first would judge the rest by their old entries.
		bIsFavoritesReconcilePending = true;
		FTSTicker::GetCoreTicker().AddTicker(TEXT("SubsonicEditorSubsystem::ReconcileFavoritesAfterUndo"), 0.0f, [WeakThis = TWeakObjectPtr<USubsonicEditorSubsystem>(this)](float)
		{
			USubsonicEditorSubsystem* EditorSubsystem = WeakThis.Get();
			if (EditorSubsystem)
			{
				EditorSubsystem->bIsFavoritesReconcilePending = false;
				EditorSubsystem->ReconcileFavorites();
			}
			return false;
		});
	}

	void USubsonicEditorSubsystem::ForEachFavorite(TFunctionRef<void(const FSoftObjectPath&, FName)> Func) const
	{
		if (const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>())
		{
			for (const FSubsonicEventFavorite& Favorite : Settings->FavoriteEvents)
			{
				Func(Favorite.Collection, Favorite.EventName);
			}
		}
	}

	bool USubsonicEditorSubsystem::IsEventFavorited(const FSoftObjectPath& Collection, FName EventName) const
	{
		if (const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>())
		{
			return Settings->FavoriteEvents.ContainsByPredicate([&Collection, EventName](const FSubsonicEventFavorite& Favorite)
			{
				return Favorite.Collection == Collection && Favorite.EventName == EventName;
			});
		}

		return false;
	}

	void USubsonicEditorSubsystem::ToggleEventFavorite(const FSoftObjectPath& Collection, FName EventName)
	{
		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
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
	}

	void USubsonicEditorSubsystem::RemoveFavorite(const FSoftObjectPath& Collection, FName EventName)
	{
		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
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
	}

	void USubsonicEditorSubsystem::RenameFavorite(const FSoftObjectPath& Collection, FName OldEventName, FName NewEventName)
	{
		if (OldEventName == NewEventName)
		{
			return;
		}

		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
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
	}

	void USubsonicEditorSubsystem::RemoveFavoritesForCollection(const FSoftObjectPath& Collection)
	{
		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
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
	}

	void USubsonicEditorSubsystem::RemapFavoriteCollection(const FSoftObjectPath& OldPath, const FSoftObjectPath& NewPath)
	{
		if (OldPath != NewPath)
		{
			if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
			{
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
		}
	}

	void USubsonicEditorSubsystem::ReconcileFavorites()
	{
		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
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
	}

	FSimpleMulticastDelegate& USubsonicEditorSubsystem::GetOnFavoritesChangedDelegate()
	{
		return OnFavoritesChanged;
	}

	Editor::AudioHandleTypes::FNameRecency& USubsonicEditorSubsystem::GetNameRecency()
	{
		return NameRecency;
	}

	const Editor::AudioHandleTypes::FNameRecency& USubsonicEditorSubsystem::GetNameRecency() const
	{
		return NameRecency;
	}

	void USubsonicEditorSubsystem::RebuildActionStructCache() const
	{
		using namespace SubsonicEditorSubsystemPrivate;

		if (bActionStructCacheStale)
		{
			bActionStructCacheStale = false;

			ActionStructs.Reset();
			ActionBindableObjectClasses.Reset();
			ActionObjectClasses.Reset();

			const UScriptStruct* ActionBaseStruct = Core::FSubsonicEventActionBase::StaticStruct();
			if (ActionBaseStruct == nullptr)
			{
				return;
			}

			// Exact class only. An action struct is a compiled-in USTRUCT, which reflection instantiates as a
			// plain UScriptStruct; the subclasses (property bags, Verse structs, Blueprint structs) carry no
			// native super struct and so can never derive from the action base. Excluding them at the hash
			// bucket keeps this proportional to native struct count rather than to loaded content.
			TSet<const UStruct*> VisitedStructs;
			TArray<const UScriptStruct*> NativeStructs;
			for (TObjectIterator<UScriptStruct> StructIterator(EObjectIteratorFlags::ExactClass); StructIterator; ++StructIterator)
			{
				const UScriptStruct* CandidateStruct = *StructIterator;
				NativeStructs.Add(CandidateStruct);
				if (CandidateStruct->IsChildOf(ActionBaseStruct))
				{
					ActionStructs.Add(CandidateStruct);
					CollectBindableObjectClasses(CandidateStruct, VisitedStructs, ActionBindableObjectClasses);
				}
			}

			// After the scan, since an instanced UStruct member's candidates come from every native UStruct.
			VisitedStructs.Reset();
			for (const TWeakObjectPtr<const UScriptStruct>& ActionStruct : ActionStructs)
			{
				CollectObjectClasses(ActionStruct.Get(), NativeStructs, VisitedStructs, ActionObjectClasses);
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
			if (ReadCollectionFromAssetData(AssetData, Entry) && !SubsonicEditorSubsystemPrivate::IsEntryEmpty(Entry))
			{
				CollectionsByPath.Add(AssetData.GetSoftObjectPath(), MoveTemp(Entry));
			}
		}

		bIsCollectionRegistryPopulated = true;
		OnCollectionRegistryChanged.Broadcast();
	}

	void USubsonicEditorSubsystem::BuildEntryFromCollection(const USubsonicEventCollection& Collection, FSubsonicCollectionRegistryEntry& OutEntry) const
	{
		OutEntry = { };

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		Definition.GetEvents().GetKeys(OutEntry.LocalEvents);
		OutEntry.LocalEvents.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		Definition.GetParameters().ForEachParameter([&OutEntry](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess)
		{
			if (!Core::DataStoreNames::IsAudioHandleParameter(Desc))
			{
				OutEntry.LocalParameters.Add(Desc.Name);
			}
		});
		OutEntry.LocalParameters.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		Core::DataStoreNames::AppendAudioHandleTags(Definition.GetParameters(), OutEntry.AudioHandleTags);
		OutEntry.AudioHandleTags.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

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

		if (!SubsonicEditorSubsystemPrivate::IsEntryEmpty(Entry))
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
		OutEntry.LocalParameters = MoveTemp(Payload.LocalParameters);
		OutEntry.Parents = MoveTemp(Payload.Parents);
		OutEntry.AudioHandleTags = MoveTemp(Payload.AudioHandleTags);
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

	void USubsonicEditorSubsystem::HandleModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
	{
		// Marked rather than rescanned: a module load is common and the scan is only worth paying once
		// something actually asks for an action struct.
		if (ChangeReason == EModuleChangeReason::ModuleLoaded || ChangeReason == EModuleChangeReason::ModuleUnloaded)
		{
			bActionStructCacheStale = true;
		}
	}
} // namespace UE::Subsonic
