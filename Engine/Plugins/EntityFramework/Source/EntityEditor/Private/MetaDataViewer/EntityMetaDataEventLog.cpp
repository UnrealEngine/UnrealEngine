// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/EntityMetaDataEventLog.h"

#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityWorldMetaData.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData::Editor::Viewer
{
	namespace Private
	{
		/** Longer property values are cut in event lines; the dump has them in full. */
		constexpr int32 MaxValueLength = 200;

		static FString ShortenValue(FString Value)
		{
			if (Value.Len() > MaxValueLength)
			{
				Value.LeftInline(MaxValueLength);
				Value += TEXT("...");
			}
			return Value;
		}

		/** The whole metadata struct as text, shortened like a field value. */
		static FString ExportMetadata(const FInstancedStruct& MetadataStruct)
		{
			FString Text;
			MetadataStruct.GetScriptStruct()->ExportText(Text, MetadataStruct.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
			return ShortenValue(MoveTemp(Text));
		}

		static FString DescribeClass(const FTopLevelAssetPath& ClassPath)
		{
			return ClassPath.IsNull() ? FString(TEXT("<unknown>")) : ClassPath.ToString();
		}

		static FString DescribeParent(const FSoftObjectPath& ParentPath)
		{
			return ParentPath.IsNull() ? FString(TEXT("<root>")) : ParentPath.ToString();
		}

		static FSoftObjectPath GetParentPath(const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
		{
			const FEntityMetaDataId Parent = Store.GetParent(Id);
			return Parent.IsSet() ? Store.GetEntityPath(Parent) : FSoftObjectPath();
		}

		/** The metadata of each struct, in order, as the store compares it. */
		using FMetadataByStruct = TArray<TPair<const UScriptStruct*, TArray<const void*>>>;

		static void AddMetadata(FMetadataByStruct& Groups, const UScriptStruct* Struct, const void* Memory)
		{
			TPair<const UScriptStruct*, TArray<const void*>>* Group = Groups.FindByPredicate([Struct](const TPair<const UScriptStruct*, TArray<const void*>>& Candidate)
			{
				return Candidate.Key == Struct;
			});
			if (!Group)
			{
				Group = &Groups.Emplace_GetRef(Struct, TArray<const void*>());
			}
			Group->Value.Add(Memory);
		}

		static const TArray<const void*>* FindMetadataGroup(const FMetadataByStruct& Groups, const UScriptStruct* Struct)
		{
			const TPair<const UScriptStruct*, TArray<const void*>>* Group = Groups.FindByPredicate([Struct](const TPair<const UScriptStruct*, TArray<const void*>>& Candidate)
			{
				return Candidate.Key == Struct;
			});
			return Group ? &Group->Value : nullptr;
		}

		/** One line per metadata count or top-level field that differs: "<Struct>.<Field>: <before> -> <after>". */
		static void DiffMetadata(const TArray<FInstancedStruct>& Before, const FEntityMetaDataStore& Store, FEntityMetaDataId Id, TArray<FString>& OutLines)
		{
			FMetadataByStruct Old;
			for (const FInstancedStruct& MetadataStruct : Before)
			{
				if (MetadataStruct.IsValid())
				{
					AddMetadata(Old, MetadataStruct.GetScriptStruct(), MetadataStruct.GetMemory());
				}
			}
			FMetadataByStruct New;
			for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
			{
				AddMetadata(New, Store.GetMetadataStruct(Ref), Store.GetMetadata(Ref));
			}

			TArray<const UScriptStruct*> Structs;
			for (const TPair<const UScriptStruct*, TArray<const void*>>& Group : Old)
			{
				Structs.AddUnique(Group.Key);
			}
			for (const TPair<const UScriptStruct*, TArray<const void*>>& Group : New)
			{
				Structs.AddUnique(Group.Key);
			}

			static const TArray<const void*> None;
			for (const UScriptStruct* Struct : Structs)
			{
				const TArray<const void*>* OldValues = FindMetadataGroup(Old, Struct);
				const TArray<const void*>* NewValues = FindMetadataGroup(New, Struct);
				const TArray<const void*>& OldList = OldValues ? *OldValues : None;
				const TArray<const void*>& NewList = NewValues ? *NewValues : None;
				if (OldList.Num() != NewList.Num())
				{
					OutLines.Add(FString::Printf(TEXT("%s: %d -> %d metadata structs"), *Struct->GetName(), OldList.Num(), NewList.Num()));
				}

				const int32 NumPairs = FMath::Min(OldList.Num(), NewList.Num());
				for (int32 Index = 0; Index < NumPairs; ++Index)
				{
					for (TFieldIterator<FProperty> It(Struct); It; ++It)
					{
						// Each element of a static array (ArrayDim > 1) on its own: "<Field>[<Element>]"
						for (int32 Element = 0; Element < It->ArrayDim; ++Element)
						{
							if (It->Identical_InContainer(OldList[Index], NewList[Index], Element))
							{
								continue;
							}
							FString OldText;
							FString NewText;
							It->ExportText_InContainer(Element, OldText, OldList[Index], nullptr, nullptr, PPF_None);
							It->ExportText_InContainer(Element, NewText, NewList[Index], nullptr, nullptr, PPF_None);
							const FString FieldName = It->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *It->GetName(), Element) : It->GetName();
							OutLines.Add(FString::Printf(TEXT("%s.%s: %s -> %s"), *Struct->GetName(), *FieldName, *ShortenValue(MoveTemp(OldText)),
								*ShortenValue(MoveTemp(NewText))));
						}
					}
				}
			}
		}
	}

	const TCHAR* LexToString(EEntityMetaDataEventKind Kind)
	{
		switch (Kind)
		{
		case EEntityMetaDataEventKind::PackageSaved:
			return TEXT("Package saved");
		case EEntityMetaDataEventKind::PackageDeleted:
			return TEXT("Package deleted");
		case EEntityMetaDataEventKind::ClassesInvalidated:
			return TEXT("Classes invalidated");
		case EEntityMetaDataEventKind::StoreChanged:
			return TEXT("Store changed");
		case EEntityMetaDataEventKind::StoreRebuilt:
			return TEXT("Store rebuilt");
		}
		return TEXT("Unknown");
	}

	FEntityMetaDataEventLog::~FEntityMetaDataEventLog()
	{
		Stop();
	}

	FEntityMetaDataEventLog& FEntityMetaDataEventLog::Get()
	{
		static FEntityMetaDataEventLog Log;
		return Log;
	}

	void FEntityMetaDataEventLog::Start()
	{
		if (bStarted)
		{
			return;
		}
		bStarted = true;

		PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FEntityMetaDataEventLog::OnPackageSaved);
		PackageDeletedHandle = UE::Editor::Assets::OnPackageDeleted.AddRaw(this, &FEntityMetaDataEventLog::OnPackageDeleted);
		MapChangeHandle = FEditorDelegates::MapChange.AddRaw(this, &FEntityMetaDataEventLog::OnMapChange);
		Rebind();
	}

	void FEntityMetaDataEventLog::Stop()
	{
		if (!bStarted)
		{
			return;
		}
		bStarted = false;

		UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
		UE::Editor::Assets::OnPackageDeleted.Remove(PackageDeletedHandle);
		FEditorDelegates::MapChange.Remove(MapChangeHandle);
		PackageSavedHandle.Reset();
		PackageDeletedHandle.Reset();
		MapChangeHandle.Reset();
		UnbindClassMetaData();
		Unbind();
	}

	void FEntityMetaDataEventLog::Rebind()
	{
		if (bStarted)
		{
			BindToClassMetaData();
			BindToEditorWorld();
		}
	}

	void FEntityMetaDataEventLog::HandleStoreChanging(const FEntityMetaDataStore& Store, const FEntityMetaDataPendingChanges& Pending)
	{
		// One change set can follow several announcements (a saved package, then the packages of its owned entities, then the packages it takes
		// out): the copies of earlier announcements are kept until the change set comes; a rebuild drops them (HandleStoreRebuilt)
		for (const TArray<FEntityMetaDataId>* Ids : { &Pending.Updating, &Pending.Reparenting, &Pending.Removing })
		{
			for (const FEntityMetaDataId Id : *Ids)
			{
				if (Store.IsValid(Id) && !Snapshots.Contains(Id))
				{
					Snapshots.Add(Id, TakeSnapshot(Store, Id));
				}
			}
		}
	}

	void FEntityMetaDataEventLog::HandleStoreChanged(const FEntityMetaDataStore& Store, const FEntityMetaDataChanges& Changes)
	{
		FEntityMetaDataEvent Event;
		Event.Kind = EEntityMetaDataEventKind::StoreChanged;
		TArray<FName> Packages;

		auto AddLine = [&Event](const FSoftObjectPath& Path, FString Text)
		{
			Event.Lines.Add({ MoveTemp(Text), Path });
		};

		// An added or removed entity in full: its record, then each metadata struct's value
		auto AddEntityLines = [&AddLine](const TCHAR* Verb, const FSnapshot& Entity)
		{
			AddLine(Entity.Path, FString::Printf(TEXT("%s %s: class %s, package %s, parent %s, %d metadata structs"), Verb, *Entity.Path.ToString(),
				*Private::DescribeClass(Entity.ClassPath), *Entity.PackageName.ToString(), *Private::DescribeParent(Entity.ParentPath), Entity.Metadata.Num()));
			for (const FInstancedStruct& MetadataStruct : Entity.Metadata)
			{
				if (const UScriptStruct* Struct = MetadataStruct.GetScriptStruct())
				{
					AddLine(Entity.Path, FString::Printf(TEXT("    %s: %s"), *Struct->GetName(), *Private::ExportMetadata(MetadataStruct)));
				}
			}
		};

		for (const FEntityMetaDataId Id : Changes.Added)
		{
			if (!Store.IsValid(Id))
			{
				continue;
			}
			const FSnapshot Entity = TakeSnapshot(Store, Id);
			Packages.AddUnique(Entity.PackageName);
			AddEntityLines(TEXT("Added"), Entity);
		}

		for (const FEntityMetaDataId Id : Changes.Updated)
		{
			if (!Store.IsValid(Id))
			{
				continue;
			}
			const FSoftObjectPath& Path = Store.GetEntityPath(Id);
			Packages.AddUnique(Store.GetPackageName(Id));
			AddLine(Path, FString::Printf(TEXT("Updated %s"), *Path.ToString()));

			const FSnapshot* Before = Snapshots.Find(Id);
			if (!Before)
			{
				AddLine(Path, TEXT("    previous values were not announced"));
				continue;
			}

			TArray<FString> Differences;
			if (Before->ClassPath != Store.GetClassPath(Id))
			{
				Differences.Add(FString::Printf(TEXT("class: %s -> %s"), *Private::DescribeClass(Before->ClassPath), *Private::DescribeClass(Store.GetClassPath(Id))));
			}
			if (Before->PackageName != Store.GetPackageName(Id))
			{
				Differences.Add(FString::Printf(TEXT("package: %s -> %s"), *Before->PackageName.ToString(), *Store.GetPackageName(Id).ToString()));
			}
			Private::DiffMetadata(Before->Metadata, Store, Id, Differences);
			if (Differences.IsEmpty())
			{
				Differences.Add(TEXT("no stored value changed (flags, or the class metadata it builds on)"));
			}
			for (FString& Difference : Differences)
			{
				AddLine(Path, TEXT("    ") + Difference);
			}
		}

		for (const FEntityMetaDataId Id : Changes.Reparented)
		{
			if (!Store.IsValid(Id))
			{
				continue;
			}
			const FSoftObjectPath& Path = Store.GetEntityPath(Id);
			Packages.AddUnique(Store.GetPackageName(Id));
			const FSnapshot* Before = Snapshots.Find(Id);
			AddLine(Path, FString::Printf(TEXT("Reparented %s: %s -> %s"), *Path.ToString(), Before ? *Private::DescribeParent(Before->ParentPath) : TEXT("<unknown>"),
				*Private::DescribeParent(Private::GetParentPath(Store, Id))));
		}

		for (const FEntityMetaDataId Id : Changes.Removed)
		{
			// The id no longer resolves: what the entity was comes from its copy
			if (const FSnapshot* Before = Snapshots.Find(Id))
			{
				Packages.AddUnique(Before->PackageName);
				AddEntityLines(TEXT("Removed"), *Before);
			}
			else
			{
				AddLine(FSoftObjectPath(), TEXT("Removed an entity that was not announced"));
			}
		}
		Snapshots.Reset();

		TArray<FString> PackageTexts;
		for (const FName PackageName : Packages)
		{
			PackageTexts.Add(FString::Printf(TEXT("%s (%s)"), *PackageName.ToString(), Store.WasPackageGatheredLive(PackageName) ? TEXT("gathered live") : TEXT("read from file")));
		}
		Event.Summary = FString::Printf(TEXT("%d added, %d updated, %d reparented, %d removed"), Changes.Added.Num(), Changes.Updated.Num(), Changes.Reparented.Num(),
			Changes.Removed.Num());
		if (!PackageTexts.IsEmpty())
		{
			Event.Summary += TEXT(" in ") + FString::Join(PackageTexts, TEXT(", "));
		}
		Add(MoveTemp(Event));
	}

	void FEntityMetaDataEventLog::HandleStoreRebuilt(const FEntityMetaDataStore& Store)
	{
		// The rescan announces changes that no change set follows; the copies taken for them name records of the rebuilt store, so
		// RecordStoreRebuilt drops them
		RecordStoreRebuilt(TEXT("Refresh"), &Store);
	}

	void FEntityMetaDataEventLog::RecordStoreRebuilt(const FString& Reason, const FEntityMetaDataStore* Store)
	{
		Snapshots.Reset();

		FEntityMetaDataEvent Event;
		Event.Kind = EEntityMetaDataEventKind::StoreRebuilt;
		Event.Summary = Store ? FString::Printf(TEXT("%s: %d entities, %d roots"), *Reason, Store->Num(), Store->NumRoots())
			: FString::Printf(TEXT("%s: no entity metadata"), *Reason);
		Add(MoveTemp(Event));
	}

	void FEntityMetaDataEventLog::Add(FEntityMetaDataEvent&& Event)
	{
		Event.Time = FDateTime::Now();
		if (Events.Num() >= MaxEvents)
		{
			Events.RemoveAt(0, Events.Num() - MaxEvents + 1);
		}
		Events.Add(MakeShared<const FEntityMetaDataEvent>(MoveTemp(Event)));
		EventsChangedEvent.Broadcast();
	}

	void FEntityMetaDataEventLog::Clear()
	{
		Events.Reset();
		EventsChangedEvent.Broadcast();
	}

	FEntityMetaDataEventLog::FSnapshot FEntityMetaDataEventLog::TakeSnapshot(const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
	{
		FSnapshot Snapshot;
		Snapshot.Path = Store.GetEntityPath(Id);
		Snapshot.ClassPath = Store.GetClassPath(Id);
		Snapshot.PackageName = Store.GetPackageName(Id);
		Snapshot.ParentPath = Private::GetParentPath(Store, Id);
		for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
		{
			FInstancedStruct& Copy = Snapshot.Metadata.AddDefaulted_GetRef();
			Copy.InitializeAs(Store.GetMetadataStruct(Ref), static_cast<const uint8*>(Store.GetMetadata(Ref)));
		}
		return Snapshot;
	}

	void FEntityMetaDataEventLog::BindToClassMetaData()
	{
		UEntityClassMetaData* Current = UEntityClassMetaData::Get();
		if (Current == ClassMetaData.Get() && ClassesInvalidatedHandle.IsValid() == (Current != nullptr))
		{
			return;
		}

		UnbindClassMetaData();
		ClassMetaData = Current;
		if (Current)
		{
			ClassesInvalidatedHandle = Current->OnClassesInvalidated().AddRaw(this, &FEntityMetaDataEventLog::OnClassesInvalidated);
		}
	}

	void FEntityMetaDataEventLog::UnbindClassMetaData()
	{
		if (UEntityClassMetaData* Subsystem = ClassMetaData.Get())
		{
			Subsystem->OnClassesInvalidated().Remove(ClassesInvalidatedHandle);
		}
		ClassesInvalidatedHandle.Reset();
		ClassMetaData.Reset();
	}

	void FEntityMetaDataEventLog::BindToEditorWorld()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		UEntityWorldMetaData* Current = UEntityWorldMetaData::Get(World);
		if (Current == WorldMetaData.Get() && StoreChangedHandle.IsValid() == (Current != nullptr))
		{
			return;
		}

		Unbind();
		WorldMetaData = Current;
		if (Current)
		{
			StoreChangingHandle = Current->OnStoreChanging().AddRaw(this, &FEntityMetaDataEventLog::HandleStoreChanging);
			StoreChangedHandle = Current->OnStoreChanged().AddRaw(this, &FEntityMetaDataEventLog::HandleStoreChanged);
			StoreRebuiltHandle = Current->OnStoreRebuilt().AddRaw(this, &FEntityMetaDataEventLog::HandleStoreRebuilt);
		}
	}

	void FEntityMetaDataEventLog::Unbind()
	{
		if (UEntityWorldMetaData* Subsystem = WorldMetaData.Get())
		{
			Subsystem->OnStoreChanging().Remove(StoreChangingHandle);
			Subsystem->OnStoreChanged().Remove(StoreChangedHandle);
			Subsystem->OnStoreRebuilt().Remove(StoreRebuiltHandle);
		}
		StoreChangingHandle.Reset();
		StoreChangedHandle.Reset();
		StoreRebuiltHandle.Reset();
		WorldMetaData.Reset();
		Snapshots.Reset();
	}

	void FEntityMetaDataEventLog::OnMapChange(uint32 MapChangeFlags)
	{
		if ((MapChangeFlags & MapChangeEventFlags::NewMap) == 0)
		{
			return;
		}

		Rebind();
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		RecordStoreRebuilt(FString::Printf(TEXT("Opened %s"), *GetPathNameSafe(World)), Subsystem ? &Subsystem->GetStore() : nullptr);
	}

	void FEntityMetaDataEventLog::OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context)
	{
		Rebind();
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		const FName PackageName = Package ? GetPackageIdentityName(*Package) : NAME_None;
		if (!Subsystem || !Subsystem->IsWorldEntityPackage(PackageName))
		{
			return;
		}

		FEntityMetaDataEvent Event;
		Event.Kind = EEntityMetaDataEventKind::PackageSaved;
		Event.Summary = FString::Printf(TEXT("Saved %s"), *PackageName.ToString());
		Event.Lines.Add({ FString::Printf(TEXT("File: %s"), *PackageFilename), FSoftObjectPath() });

		// The same test as the store's package watcher: these saves do not change the file the package loads from
		if (Context.IsProceduralSave() || !Context.IsUpdatingLoadedPath() || PackageFilename.IsEmpty())
		{
			Event.Lines.Add({ TEXT("Not applied to the store: procedural save, or saved to another location (autosave)"), FSoftObjectPath() });
		}
		else
		{
			Event.Lines.Add({ TEXT("Applied to the store on the next tick"), FSoftObjectPath() });
		}
		Add(MoveTemp(Event));
	}

	void FEntityMetaDataEventLog::OnPackageDeleted(UPackage* Package)
	{
		Rebind();
		const UEntityWorldMetaData* Subsystem = WorldMetaData.Get();
		const FName PackageName = Package ? GetPackageIdentityName(*Package) : NAME_None;
		if (!Subsystem || !Subsystem->IsWorldEntityPackage(PackageName))
		{
			return;
		}

		FEntityMetaDataEvent Event;
		Event.Kind = EEntityMetaDataEventKind::PackageDeleted;
		Event.Summary = FString::Printf(TEXT("Deleted %s"), *PackageName.ToString());
		Event.Lines.Add({ TEXT("Its entities are removed from the store on the next tick"), FSoftObjectPath() });
		Add(MoveTemp(Event));
	}

	void FEntityMetaDataEventLog::OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths)
	{
		if (ClassPaths.IsEmpty())
		{
			return;
		}

		FEntityMetaDataEvent Event;
		Event.Kind = EEntityMetaDataEventKind::ClassesInvalidated;
		Event.Summary = FString::Printf(TEXT("%d prefab classes dropped from the class metadata"), ClassPaths.Num());
		for (const FTopLevelAssetPath& ClassPath : ClassPaths)
		{
			Event.Lines.Add({ ClassPath.ToString(), FSoftObjectPath() });
		}
		Add(MoveTemp(Event));
	}
}
