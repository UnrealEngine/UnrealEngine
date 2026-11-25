// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataCommandUtils.h"
#include "EntityMetaDataEnabledForTests.h"

#include "Algo/Reverse.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/PackageReader.h"
#include "AssetRegistry/PackageStructuredMetadataReader.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataStore.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "LoadingRules/EntityMetaDataScanLoadingRules.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "OverriddenObjectsExternalPackageHelpers.h"
#include "Serialization/ImportTypeHierarchy.h"
#include "UObject/Class.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace UE::EntityMetaData
{

namespace Private
{
	// Off until something consumes the metadata: otherwise every map open pays for a scan nothing reads. Read only: the console cannot turn
	// the metadata on or off in a running editor; tests switch it from code (ApplyEntityMetaDataEnabledChange)
	static bool bEnabled = false;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("SceneGraph.EntityMetaData.Enabled"),
		bEnabled,
		TEXT("Creates UEntityClassMetaData and UEntityWorldMetaData, which read the entity metadata of prefabs and editor worlds from the package headers on disk. Read only: set it in the [ConsoleVariables] of an ini or on the command line (-dpcvars), for the editor's startup. Never in commandlets."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			ApplyEntityMetaDataEnabledChange();
		}),
		ECVF_ReadOnly
	);

	// Guards the recursion over nested external entity packages; the entity hierarchy is never this deep in practice
	constexpr int32 MaxScanDepth = 32;

	static const FName NAME_EntityTypeName(TEXT("entity"));
	static const FName NAME_ParentClassTag(TEXT("ParentClass"));

	/**
	 * Flags every entity a package read lists with InIssue: what the package says about any of them cannot be told apart, so none of them can
	 * be read from it (its structured metadata index cannot be read, an entry no longer names its object or its struct, or nothing marks
	 * the package as written with entity metadata).
	 */
	static void FlagAllPackageEntities(EIssue InIssue, FPackageContents& InOutContents)
	{
		for (FPackageEntity& Entity : InOutContents.Entities)
		{
			Entity.Issues |= InIssue;
		}
	}

	/**
	 * Flags the entities of a package saved without entity metadata: one whose structured metadata holds no marker the writer adds to every
	 * package it saves (FEntityMetaDataPackageMarker, on the package's outermost entities) in the version this reader reads (bInMarked, noted
	 * by ReadStructuredMetadataEntries, which adds no marker to any entity's metadata: a marker says nothing about one entity).
	 *
	 * Without the marker, every entity of the package is flagged MetaDataUnreadable until the package is saved with entity metadata. Why: the
	 * package was saved with nothing written (entity metadata off, or saved before the marker existed), so an entity with no record of its
	 * own would read as inheriting everything from its levels.
	 *
	 * Logged once per package read, at Verbose: with entity metadata off every package lacks the marker, and the flag on each entity already
	 * says so (FEntityMetaDataStore::AddIssues logs no Warning for the flag).
	 */
	static void CheckWrittenMarker(bool bInMarked, FPackageContents& InOutContents)
	{
		if (!bInMarked && !InOutContents.Entities.IsEmpty())
		{
			UE_LOGF(LogEntityMetaData, Verbose, "'%ls' was saved without entity metadata (no marker of version %d): its %d entities read as unavailable until it is saved with entity metadata.", *InOutContents.PackageName.ToString(), FEntityMetaDataPackageMarker::CurrentVersion, InOutContents.Entities.Num());
			FlagAllPackageEntities(EIssue::MetaDataUnreadable, InOutContents);
		}
	}

	/**
	 * Whether InPath is one of InRoots or an object below one of them: an export's children follow a '.', or a ':' after a top-level object
	 * (Default__P_Truck_C:Cab, then Default__P_Truck_C:Cab.Seat).
	 */
	static bool IsAtOrBelowAny(const FString& InPath, const TArray<FString>& InRoots)
	{
		return InRoots.ContainsByPredicate([&InPath](const FString& Root) { return InPath == Root || (InPath.StartsWith(Root) && InPath.Len() > Root.Len() && (InPath[Root.Len()] == TCHAR('.') || InPath[Root.Len()] == TCHAR(':'))); });
	}

	/**
	 * Everything the scan decides about the entities of one package before it joins a store, in one place, so that every read of a
	 * package's file applies the same rules:
	 *
	 * - A decoded override record gets the classes of the objects its package saves (FEntityMetaDataRecordDecoded::ExportClasses, from the
	 *   export table), the only source of the classes of what it lists, and is checked (PrepareLoadedRecord: format
	 *   version, class redirects on its entity class). A record written in another format version is dropped -- composing that record would
	 *   describe a different entity -- and the entity flagged MetaDataUnreadable until its package is saved again: without the flag, an
	 *   instance's entity would read its parent levels' values as if it had overridden nothing.
	 * - A second metadata struct of a type the entity already holds flags the entity DuplicateMetadata: the store keeps one pool per
	 *   struct type and lookup by type returns the first of them, so no consumer could tell there was a second. The entity is
	 *   flagged rather than the read stopped: the rest of what the package says is still readable.
	 * - An entity's class is the one loading creates it with (HierarchyLoadingRules::GetEntityClassOnLoad: the instance-only class redirects); an
	 *   entity whose class such a redirect removes, or that a class redirect with value changes renames to no name, is left out with
	 *   everything the package holds below it, as loading never creates them. One such a redirect renames to another name is kept and
	 *   flagged (FPackageEntity::bRenamedOnLoad): loading creates it, and everything inside it, under another path than the saved one.
	 *   Only the renamed entity is flagged: composing reads what is inside it NotRepresentable through the store's parents (IsRenamedOnLoad),
	 *   the children saved in other packages included.
	 *   Returns the paths of the entities left out that way, so that the caller drops them from the owners of externally saved entities
	 *   too (RemoveNotCreatedOwners): loading does not open the packages of a child it does not create the owner of.
	 *
	 * Runs before the contents are applied to a store, so the store compares and keeps prepared records only.
	 */
	static TArray<FString> PrepareContents(FPackageContents& InOutContents)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::PrepareContents);
		TArray<FString> NotCreated;
		for (FPackageEntity& Entity : InOutContents.Entities)
		{
			FTopLevelAssetPath ClassOnLoad;
			bool bRenamedOnLoad = false;
			if (!HierarchyLoadingRules::GetEntityClassOnLoad(Entity.Path, Entity.ClassPath, ClassOnLoad, bRenamedOnLoad))
			{
				UE_LOGF(LogEntityMetaData, Verbose, "'%ls' in '%ls' is of a class an instance-only redirect removes, or renamed to no name by a class redirect ('%ls'): left out with everything below it, as loading never creates them.", *Entity.Path.ToString(), *InOutContents.PackageName.ToString(), *Entity.ClassPath.ToString());
				NotCreated.Add(Entity.Path.ToString());
				continue;
			}
			Entity.bRenamedOnLoad = bRenamedOnLoad;
			Entity.ClassPath = ClassOnLoad;
		}
		if (!NotCreated.IsEmpty())
		{
			// Loading creates nothing inside an export it filters out: the entities the package holds inside a left-out entity are left out too
			InOutContents.Entities.RemoveAll([&NotCreated](const FPackageEntity& Entity)
			{
				return IsAtOrBelowAny(Entity.Path.ToString(), NotCreated);
			});
		}
		// The records of another format version, counted for one line per package: a package saved by an older format has one per entity
		int32 NumOtherVersion = 0;
		int32 OtherVersion = 0;
		for (FPackageEntity& Entity : InOutContents.Entities)
		{
			TSet<const UScriptStruct*, DefaultKeyFuncs<const UScriptStruct*>, TInlineSetAllocator<4>> Seen;
			for (int32 MetadataIndex = 0; MetadataIndex < Entity.Metadata.Num(); ++MetadataIndex)
			{
				FPackageMetadataStruct& MetadataStruct = Entity.Metadata[MetadataIndex];
				const UScriptStruct* Struct = MetadataStruct.Value.GetScriptStruct();
				if (FEntityMetaDataSavedRecord* Record = MetadataStruct.Value.GetMutablePtr<FEntityMetaDataSavedRecord>())
				{
					// The classes of what the record lists: the objects its package saves. A record read from the file has none (never
					// saved)
					Record->Decoded.ExportClasses = Entity.ExportClasses;
					// Its entity class is not checked here: whether loading finds it is decided when composing
					// (EIssue::ClassMissing), since the prefab can be deleted or restored after the scan. Component
					// and subobject classes are checked when composing too.
					FString Error;
					const bool bPrepared = Record::PrepareLoadedRecord(*Record, &Error);
					if (!bPrepared)
					{
						// A record of another format version is counted for one line for the package, after the loop; any other refusal is logged
						// for the record
						if (Record->FormatVersion != FEntityMetaDataSavedRecord::CurrentFormatVersion)
						{
							++NumOtherVersion;
							OtherVersion = Record->FormatVersion;
						}
						else
						{
							UE_LOGF(LogEntityMetaData, Warning, "Override record of '%ls' in '%ls' is ignored: %ls.", *Entity.Path.ToString(), *InOutContents.PackageName.ToString(), *Error);
						}
						Entity.Issues |= EIssue::MetaDataUnreadable;
						Entity.Metadata.RemoveAt(MetadataIndex);
						--MetadataIndex;
						continue;
					}
				}

				bool bAlreadySeen = false;
				Seen.Add(Struct, &bAlreadySeen);
				if (bAlreadySeen)
				{
					Entity.Issues |= EIssue::DuplicateMetadata;
				}
			}
			// An entity the package exports without a record of its own: the classes of what the package saves below it, which loading keeps
			// on an instance level (FEntityMetaDataExportClasses, KEB_InstanceSubObjectKeepsSavedClass)
			if (!Seen.Contains(FEntityMetaDataSavedRecord::StaticStruct()) && !Entity.ExportClasses.ClassesByExportKey.IsEmpty())
			{
				FPackageMetadataStruct& Classes = Entity.Metadata.AddDefaulted_GetRef();
				Classes.Value.InitializeAs<FEntityMetaDataExportClasses>(Entity.ExportClasses);
			}
		}
		// The format of the last such record is named: a package is saved in one format, so all of them share it
		UE_CLOGF(NumOtherVersion > 0, LogEntityMetaData, Log, "%d override records in '%ls' are ignored until the package is saved again: written in record format %d, this reader reads %d.", NumOtherVersion, *InOutContents.PackageName.ToString(), OtherVersion, FEntityMetaDataSavedRecord::CurrentFormatVersion);
		return NotCreated;
	}

	/**
	 * Drops from InOutOwners (the owners of externally saved entities a read listed) every entity PrepareContents left out and every entity below
	 * one, so that the packages of their children are never visited: loading does not create a child whose owner it does not create, nor open
	 * the child's package.
	 */
	static void RemoveNotCreatedOwners(const TArray<FString>& InNotCreated, TArray<FSoftObjectPath>* InOutOwners)
	{
		if (InOutOwners != nullptr && !InNotCreated.IsEmpty())
		{
			InOutOwners->RemoveAll([&InNotCreated](const FSoftObjectPath& Owner) { return IsAtOrBelowAny(Owner.ToString(), InNotCreated); });
		}
	}

	/** Class path of the engine's removal placeholder (UOverrideRemovePlaceholder), checked by path in package headers. */
	static FTopLevelAssetPath GetOverrideRemovePlaceholderClassPath()
	{
		return UOverrideRemovePlaceholder::StaticClass()->GetClassPathName();
	}

	/** Name of the object a removal placeholder names as removed: the last element of its path (the asset name for a top-level asset). */
	static FName GetRemovedObjectName(const FSoftObjectPath& InRemovedPath)
	{
		return FName(FPackageName::ObjectPathToObjectName(InRemovedPath.ToString()));
	}

	/**
	 * A removal placeholder of an entity's owned entities, as the placeholder's owner and the removed child's name. When an entity saves
	 * its owned entities in their own packages, the engine writes one placeholder per child the entity removed, each in a package of the
	 * placeholder's own; other placeholders (of other properties) are not removals of child entities.
	 */
	static bool MakeRemovalPlaceholder(const FSoftObjectPath& InOwnerPath, const FString& InOverrideProperty, const FSoftObjectPath& InRemovedPath, FEntityRemovalPlaceholder& OutRemoval)
	{
		if (InOwnerPath.IsNull() || InRemovedPath.IsNull() || FName(*InOverrideProperty) != verse::entity::GetOwnedEntitiesPropertyFName())
		{
			return false;
		}
		OutRemoval.Owner = InOwnerPath;
		OutRemoval.RemovedPath = InRemovedPath;
		return !GetRemovedObjectName(InRemovedPath).IsNone();
	}

	static const FTopLevelAssetPath ObjectRedirectorClassPath(TEXT("/Script/CoreUObject"), TEXT("ObjectRedirector"));

	struct FScanContext
	{
		FEntityMetaDataStore& Store;
		const FScanOptions& Options;
		FScanResult Result;
		TSet<FName> VisitedPackages;

		/** What applying the packages changed in Store, when the caller reports it; null for a full read (the store was reset). */
		FEntityMetaDataChanges* Changes = nullptr;

		/** The scanned (root) package: every external entity package of its tree is named, and stored, under it. */
		FName RootPackageName;
		/** The root package's file without its extension: the folder its external entity packages are stored under. */
		FString RootDirectory;

		FScanContext(FEntityMetaDataStore& InStore, const FScanOptions& InOptions, FName InRootPackageName, const FString& InRootDirectory)
			: Store(InStore)
			, Options(InOptions)
			, RootPackageName(InRootPackageName)
			, RootDirectory(InRootDirectory)
		{
		}
	};

	/** Reading state of one package: its entities by path, and the entity classification cache. */
	struct FPackageReadContext
	{
		FPackageContents& Contents;
		const FScanOptions& Options;
		FScanResult& Result;
		TMap<FSoftObjectPath, int32> EntityByPath;
		/** Header-only entity classification per class path, so each class is decided once per package. */
		TMap<FTopLevelAssetPath, bool> IsEntityClassCache;
		/** Whether the package's structured metadata holds the marker the writer adds (FEntityMetaDataPackageMarker) in the version this reader reads. */
		bool bMarked = false;

		FPackageReadContext(FPackageContents& InContents, const FScanOptions& InOptions, FScanResult& InResult)
			: Contents(InContents)
			, Options(InOptions)
			, Result(InResult)
		{
		}

		FPackageEntity& FindOrAddEntity(const FSoftObjectPath& Path)
		{
			if (const int32* Found = EntityByPath.Find(Path))
			{
				return Contents.Entities[*Found];
			}
			const int32 Index = Contents.Entities.AddDefaulted();
			Contents.Entities[Index].Path = Path;
			EntityByPath.Add(Path, Index);
			return Contents.Entities[Index];
		}
	};

	/**
	 * Full object path of a linker table entry, built the way FPackageReader::ConvertLinkerTableToPaths and
	 * FExternalObjectsOverrideHelper's BuildExportPath do it: Package.TopLevel:Sub.Sub, walking OuterIndex through the
	 * export and import tables. An import chain that ends in a package import yields that package's name.
	 */
	static FSoftObjectPath BuildObjectPath(FName PackageName, const TArray<FObjectExport>& Exports, const TArray<FObjectImport>& Imports,
		FPackageIndex Index, int32 RecursionDepth = 0)
	{
		if (Index.IsNull() || RecursionDepth > Exports.Num() + Imports.Num())
		{
			return FSoftObjectPath();
		}

		FPackageIndex OuterIndex;
		FName ObjectName;
		if (Index.IsExport())
		{
			if (!Exports.IsValidIndex(Index.ToExport()))
			{
				return FSoftObjectPath();
			}
			OuterIndex = Exports[Index.ToExport()].OuterIndex;
			ObjectName = Exports[Index.ToExport()].ObjectName;
		}
		else
		{
			if (!Imports.IsValidIndex(Index.ToImport()))
			{
				return FSoftObjectPath();
			}
			OuterIndex = Imports[Index.ToImport()].OuterIndex;
			ObjectName = Imports[Index.ToImport()].ObjectName;
		}

		if (ObjectName.IsNone())
		{
			return FSoftObjectPath();
		}

		const FSoftObjectPath OuterPath = BuildObjectPath(PackageName, Exports, Imports, OuterIndex, RecursionDepth + 1);
		if (OuterPath.IsNull())
		{
			// Top of the chain: an export belongs to this package, an import without outer is a package
			if (Index.IsExport())
			{
				return FSoftObjectPath::ConstructFromAssetPath(FTopLevelAssetPath(PackageName, ObjectName));
			}
			return FSoftObjectPath::ConstructFromAssetPath(FTopLevelAssetPath(ObjectName, NAME_None));
		}
		if (OuterPath.GetAssetFName().IsNone())
		{
			return FSoftObjectPath::ConstructFromAssetPath(FTopLevelAssetPath(OuterPath.GetLongPackageFName(), ObjectName));
		}
		if (OuterPath.GetSubPathString().IsEmpty())
		{
			return FSoftObjectPath::ConstructFromAssetPathAndSubpath(OuterPath.GetAssetPath(), ObjectName.ToString());
		}
		return FSoftObjectPath::ConstructFromAssetPathAndSubpath(OuterPath.GetAssetPath(),
			OuterPath.GetSubPathString() + TEXT(".") + ObjectName.ToString());
	}

	/**
	 * Fills the ExportClasses of the entities found among the exports (FPackageEntity::ExportClasses): each other export that has
	 * an entity export in its outer chain is listed under the nearest such entity, by the export's path relative to that entity (the object
	 * names of the export's outer chain), with the class the export table names (the export's class import, which the asset header patcher
	 * keeps correct), which is the class loading creates the object of. A record takes the classes of everything the record lists from
	 * there (FEntityMetaDataRecordDecoded::ExportClasses).
	 */
	static void ReadExportClassesFromExportTable(FName InPackageName, const TArray<FObjectExport>& InExports, const TArray<FObjectImport>& InImports, FPackageReadContext& InOutContext)
	{
		TMap<int32, int32> EntityByExport;
		for (int32 ExportIdx = 0; ExportIdx < InExports.Num(); ++ExportIdx)
		{
			if (const int32* Entity = InOutContext.EntityByPath.Find(BuildObjectPath(InPackageName, InExports, InImports, FPackageIndex::FromExport(ExportIdx))))
			{
				EntityByExport.Add(ExportIdx, *Entity);
			}
		}
		if (EntityByExport.IsEmpty())
		{
			return;
		}
		for (int32 ExportIdx = 0; ExportIdx < InExports.Num(); ++ExportIdx)
		{
			if (EntityByExport.Contains(ExportIdx))
			{
				continue;
			}
			TArray<FName, TInlineAllocator<8>> Names;
			const int32* Entity = nullptr;
			for (FPackageIndex Outer = FPackageIndex::FromExport(ExportIdx); Outer.IsExport() && InExports.IsValidIndex(Outer.ToExport()) && Names.Num() <= InExports.Num(); Outer = InExports[Outer.ToExport()].OuterIndex)
			{
				Entity = EntityByExport.Find(Outer.ToExport());
				if (Entity != nullptr)
				{
					break;
				}
				Names.Add(InExports[Outer.ToExport()].ObjectName);
			}
			if (Entity != nullptr && !Names.IsEmpty())
			{
				const FSoftObjectPath ClassPath = BuildObjectPath(InPackageName, InExports, InImports, InExports[ExportIdx].ClassIndex);
				// The names were gathered from the object outward: the key starts from the outermost one (the component)
				Algo::Reverse(Names);
				InOutContext.Contents.Entities[*Entity].ExportClasses.ClassesByExportKey.Add(FEntityMetaDataExportClasses::MakeExportKey(Names), FSoftClassPath(ClassPath.ToString()));
			}
		}
	}

	/**
	 * Header-only classification of a class as an entity class: a loaded class is asked directly; an unloaded one (prefab
	 * generated class, Verse class not loaded yet) is recognized through the package's import type hierarchies, which
	 * SavePackage writes for every class deriving from entity.
	 */
	static bool IsEntityClass(const FTopLevelAssetPath& ClassPath,
		const TMap<FSoftObjectPath, UE::Serialization::Private::FImportTypeHierarchy>& TypeHierarchies, FPackageReadContext& Context)
	{
		if (const bool* Cached = Context.IsEntityClassCache.Find(ClassPath))
		{
			return *Cached;
		}

		bool bIsEntity = false;
		if (const UClass* Class = FindObject<UClass>(ClassPath))
		{
			bIsEntity = Class->IsChildOf(verse::entity::StaticClass());
		}
		else if (const UE::Serialization::Private::FImportTypeHierarchy* Hierarchy = TypeHierarchies.Find(FSoftObjectPath(ClassPath)))
		{
			for (const UE::Serialization::Private::FTypeResource& SuperType : Hierarchy->GetSuperTypes())
			{
				if (SuperType.TypeName == NAME_EntityTypeName)
				{
					bIsEntity = true;
					break;
				}
			}
		}

		Context.IsEntityClassCache.Add(ClassPath, bIsEntity);
		return bIsEntity;
	}

	/** Parent class of a class export from the import type hierarchies, or empty when the package has none for it. */
	static FTopLevelAssetPath GetParentClassPath(const FSoftObjectPath& ClassPath,
		const TMap<FSoftObjectPath, UE::Serialization::Private::FImportTypeHierarchy>& TypeHierarchies)
	{
		if (const UE::Serialization::Private::FImportTypeHierarchy* Hierarchy = TypeHierarchies.Find(ClassPath))
		{
			if (!Hierarchy->GetSuperTypes().IsEmpty())
			{
				const UE::Serialization::Private::FTypeResource& SuperType = Hierarchy->GetSuperTypes()[0];
				return FTopLevelAssetPath(SuperType.PackageName, SuperType.TypeName);
			}
		}
		return FTopLevelAssetPath();
	}

	/** Parent class from the prefab asset's ParentClass asset registry tag, for packages saved without import type hierarchies. */
	static FTopLevelAssetPath GetParentClassPathFromAssetTags(FPackageReader& Reader)
	{
		FTopLevelAssetPath ParentClassPath;
		TArray<FAssetData*> AssetDatas;
		// The reader allocates every entry (FPackageReader::ReadAssetRegistryData): freed on every path out, also when the read fails part way
		ON_SCOPE_EXIT
		{
			for (FAssetData* AssetData : AssetDatas)
			{
				delete AssetData;
			}
		};
		bool bIsCookedWithoutAssetData = false;
		if (Reader.ReadAssetRegistryData(AssetDatas, bIsCookedWithoutAssetData))
		{
			for (FAssetData* AssetData : AssetDatas)
			{
				FString ParentClassText;
				if (ParentClassPath.IsNull() && AssetData->GetTagValue(NAME_ParentClassTag, ParentClassText))
				{
					ParentClassPath = FTopLevelAssetPath(FPackageName::ExportTextPathToObjectPath(ParentClassText));
				}
			}
		}
		return ParentClassPath;
	}

	/**
	 * Adds the removal placeholders among a package's exports to InOutContents.RemovalPlaceholders: the removed child is named by the
	 * placeholder's asset registry tags, the same tags loading reads to remove it (FExternalObjectsOverrideHelper::GetOverridesFromExternalObjects).
	 * False when the asset registry data naming them cannot be read: the package is then unreadable.
	 */
	static bool ReadRemovalPlaceholders(FPackageReader& InOutReader, FName InPackageName, const TArray<FObjectExport>& InExports, const TArray<FObjectImport>& InImports, FPackageContents& InOutContents)
	{
		TArray<int32> PlaceholderExports;
		for (int32 ExportIdx = 0; ExportIdx < InExports.Num(); ++ExportIdx)
		{
			if (BuildObjectPath(InPackageName, InExports, InImports, InExports[ExportIdx].ClassIndex).GetAssetPath() == GetOverrideRemovePlaceholderClassPath())
			{
				PlaceholderExports.Add(ExportIdx);
			}
		}
		if (PlaceholderExports.IsEmpty())
		{
			return true;
		}

		TArray<FAssetData*> AssetDatas;
		// The reader allocates every entry (FPackageReader::ReadAssetRegistryData): freed on every path out
		ON_SCOPE_EXIT
		{
			for (FAssetData* AssetData : AssetDatas)
			{
				delete AssetData;
			}
		};
		bool bIsCookedWithoutAssetData = false;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadAssetRegistryData);
			// The removals are named by these tags: a part read would apply only some of them, so the package is unreadable
			if (!InOutReader.ReadAssetRegistryData(AssetDatas, bIsCookedWithoutAssetData))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Package '%ls': the asset registry data naming its removal placeholders could not be read; the package is not read.", *InPackageName.ToString());
				return false;
			}
		}
		// The operations are decided by loading's own decoding of these tags (FExternalObjectsOverrideHelper::MakeExternalObjectOverrides,
		// which loading runs over the asset registry's results through GetExternalObjectOverrides; here over the package's own asset
		// registry data)
		TArray<FExternalObjectsOverrideHelper::FExternalAsset> Externals;
		FExternalObjectsOverrideHelper::MakeExternalObjectOverrides(TConstArrayView<const FAssetData*>(AssetDatas.GetData(), AssetDatas.Num()), verse::entity::GetOwnedEntitiesPropertyFName(), /*bInConsiderExternalsWithoutPropertyTagsAsAdded*/ true, Externals);
		for (const int32 ExportIdx : PlaceholderExports)
		{
			const FObjectExport& Export = InExports[ExportIdx];
			for (const FExternalObjectsOverrideHelper::FExternalAsset& External : Externals)
			{
				if (External.AssetName == Export.ObjectName && External.OverrideOperation == EOverriddenPropertyOperation::Remove)
				{
					FEntityRemovalPlaceholder Removal;
					if (MakeRemovalPlaceholder(BuildObjectPath(InPackageName, InExports, InImports, Export.OuterIndex), verse::entity::GetOwnedEntitiesPropertyFName().ToString(), FSoftObjectPath(External.RemovedObjectDefaultValue.ToString()), Removal))
					{
						InOutContents.RemovalPlaceholders.Add(MoveTemp(Removal));
					}
				}
			}
		}
		return true;
	}

	/**
	 * Reads every entry of a package's structured metadata into the entities of InOutContext, in the index's order. Iterated by entry
	 * (FReader::GetEntries, FReader::ReadEntry), one entry per index entry, rather than looked up by object and struct (FReader::Read): a second
	 * entry of the same object and struct is read too (the store flags it DuplicateMetadata), and an entry whose tables no longer name its
	 * object is seen (it flags the package's entities MetaDataUnreadable). The marker (FEntityMetaDataPackageMarker) is noted in
	 * InOutContext.bMarked and added to no entity.
	 */
	static void ReadStructuredMetadataEntries(const UE::PackageStructuredMetadata::FReader& InReader, FName InPackageName, FPackageReadContext& InOutContext)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::DecodePayloads);
		bool bTablesDamaged = false;
		const TConstArrayView<UE::PackageStructuredMetadata::FReader::FEntryInfo> Entries = InReader.GetEntries();
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			// The reader turns the entries back into full paths, following outer chains across the import and export tables (an external
			// object's real path), and applies the struct redirects
			const UE::PackageStructuredMetadata::FReader::FEntryInfo& Entry = Entries[EntryIndex];
			if (Entry.ObjectPath.IsNull() || Entry.StructPath.IsNull())
			{
				// The entry no longer names its object or its struct: the tables are inconsistent, and which entity the entry belonged to cannot
				// be known, so every entity of the package is flagged once every entry is read
				UE_LOGF(LogEntityMetaData, Warning, "A structured metadata entry of '%ls' names no object or no struct ('%ls', '%ls'): the package's entities read as unavailable.", *InPackageName.ToString(), *Entry.ObjectPath.ToString(), *Entry.StructPath.ToString());
				bTablesDamaged = true;
				continue;
			}
			const UScriptStruct* Struct = Entry.Struct;
			if (!Struct)
			{
				// A struct that no longer exists: what it held is gone for loading too. Data the package holds and the store loses: once
				// per struct, as a renamed struct without a redirect hits every package
				static TSet<FTopLevelAssetPath> ReportedStructPaths;
				bool bAlreadyReported = false;
				ReportedStructPaths.Add(Entry.StructPath, &bAlreadyReported);
				UE_CLOGF(!bAlreadyReported, LogEntityMetaData, Warning, "Skipping structured metadata entries of unknown struct %ls (first in '%ls'); a renamed struct needs a StructRedirect", *Entry.StructPath.ToString(), *InPackageName.ToString());
				UE_LOGF(LogEntityMetaData, Verbose, "Skipping structured metadata entry %ls of '%ls': unknown struct %ls", *Entry.ObjectPath.ToString(), *InPackageName.ToString(), *Entry.StructPath.ToString());
				continue;
			}

			if (Struct == FEntityMetaDataPackageMarker::StaticStruct())
			{
				// The marker says how the package was saved, nothing about the entity it is written on: noted, kept out of every entity's
				// metadata (the store would keep it as one of that entity's metadata structs). A marker that cannot be read marks nothing
				FEntityMetaDataPackageMarker Marker;
				if (InReader.ReadEntry(EntryIndex, &Marker))
				{
					InOutContext.bMarked |= Marker.Version == FEntityMetaDataPackageMarker::CurrentVersion;
				}
				else
				{
					UE_LOGF(LogEntityMetaData, Warning, "Could not read the entity metadata marker of '%ls': the package reads as saved without entity metadata.", *InPackageName.ToString());
				}
				continue;
			}

			// Contributing objects are entities by construction (components write into their entity's context)
			FPackageEntity& Entity = InOutContext.FindOrAddEntity(Entry.ObjectPath);
			FPackageMetadataStruct& MetadataStruct = Entity.Metadata.AddDefaulted_GetRef();
			MetadataStruct.Value.InitializeAs(Struct);

			// Nothing is loaded: a reference to an object not in memory is left null and its path listed with the metadata struct
			bool bRead = InReader.ReadEntry(EntryIndex, MetadataStruct.Value.GetMutableMemory(), &MetadataStruct.UnresolvedObjectPaths);
			if (bRead && InOutContext.Options.bLoadReferencedObjects && !MetadataStruct.UnresolvedObjectPaths.IsEmpty())
			{
				// The reader never loads: load what it could not find, then read again so the references resolve
				for (const FSoftObjectPath& UnresolvedPath : MetadataStruct.UnresolvedObjectPaths)
				{
					UnresolvedPath.TryLoad();
				}
				MetadataStruct.Value.InitializeAs(Struct);
				MetadataStruct.UnresolvedObjectPaths.Reset();
				bRead = InReader.ReadEntry(EntryIndex, MetadataStruct.Value.GetMutableMemory(), &MetadataStruct.UnresolvedObjectPaths);
			}
			if (!bRead)
			{
				// A payload can fail after part of it was decoded: a half-read value would compose as if it were the whole one (a record
				// with default fields folds its parent levels' values and reads valid), so it is dropped and the entity flagged instead
				UE_LOGF(LogEntityMetaData, Warning, "Could not read structured metadata payload %ls (%ls) of '%ls': dropped, the entity reads as unavailable.", *Entry.ObjectPath.ToString(), *Entry.StructPath.ToString(), *InPackageName.ToString());
				Entity.Metadata.Pop();
				Entity.Issues |= EIssue::MetaDataUnreadable;
			}
		}
		if (bTablesDamaged)
		{
			FlagAllPackageEntities(EIssue::MetaDataUnreadable, InOutContext.Contents);
		}
	}

	/** False when the package's structured metadata index cannot be read (every entity of the package is then flagged MetaDataUnreadable). */
	static bool ReadStructuredMetadataInto(FPackageReader& Reader, FName PackageName, FPackageReadContext& Context)
	{
		UE::PackageStructuredMetadata::FReader MetadataReader;
		bool bOpened = false;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadMetaDataIndex);
			bOpened = UE::PackageStructuredMetadata::OpenReader(Reader, MetadataReader);
		}
		if (!bOpened)
		{
			// No entry can be found without the index: what the package says about any of its entities is unknown, so every one of them is
			// flagged rather than left to read as inheriting everything
			UE_LOGF(LogEntityMetaData, Warning, "Could not read the package structured metadata of '%ls': its %d entities read as unavailable.", *PackageName.ToString(), Context.Contents.Entities.Num());
			FlagAllPackageEntities(EIssue::MetaDataUnreadable, Context.Contents);
			return false;
		}
		ReadStructuredMetadataEntries(MetadataReader, PackageName, Context);
		return true;
	}

	/**
	 * Whether the scanned package was saved with entity metadata (FScanResult::bRootPackageHasEntityMetaData): its structured metadata holds
	 * the marker of the version being read (bInMarked, noted by ReadStructuredMetadataEntries). Only for the root package, told by name:
	 * every package of the scan is read into the same FScanResult.
	 */
	static void NoteRootPackageMetaData(FName InPackageName, bool bInMarked, FScanResult& InOutResult)
	{
		if (InOutResult.RootPackageName.IsNone() || InPackageName != InOutResult.RootPackageName)
		{
			return;
		}
		InOutResult.bRootPackageHasEntityMetaData |= bInMarked;
	}

	// Declared ahead of its definition: VisitPackage and VisitOwnedEntityPackages call each other
	static void VisitOwnedEntityPackages(TConstArrayView<FSoftObjectPath> InOwners, int32 InDepth, FScanContext& InOutContext);

	/**
	 * Reads a package, applies the package, then visits the packages of the entities the package owns externally (VisitOwnedEntityPackages).
	 * Depth 0 is the scanned package; a deeper package is an external entity package found in an owner's folder, applied only when the
	 * package is an external entity package of the store (FEntityMetaDataStore::IsExternalEntityPackage, the rule a saved package is applied
	 * by too): the owner was applied before the package. A package holding only removal placeholders is applied too, as loading applies the
	 * removals it records: an owner Truck_1 that saves its owned entities in their own packages and removed its inherited child Trailer gets a
	 * placeholder package in Truck_1's folder, which holds no entity. Returns whether the package was applied.
	 */
	static bool VisitPackage(const FString& Filename, FName PackageName, int32 Depth, FScanContext& Context, bool* bOutReadFailed = nullptr)
	{
		if (Depth > MaxScanDepth || Context.VisitedPackages.Contains(PackageName))
		{
			UE_LOGF(LogEntityMetaData, Warning, "Skipping '%ls': already visited or too deep", *PackageName.ToString());
			return false;
		}
		Context.VisitedPackages.Add(PackageName);

		FPackageContents Contents;
		TArray<FSoftObjectPath> ExternalEntityOwners;
		if (!ReadPackageContents(Filename, PackageName, Context.Options, Contents, &Context.Result, &ExternalEntityOwners))
		{
			// Skipped. Loading fails a package it cannot read too, but a read can also fail for a while only (a file locked by a sync), and
			// the two are not told apart: the caller flags the owners of an external entity package (VisitOwnedEntityPackages)
			if (bOutReadFailed != nullptr)
			{
				*bOutReadFailed = true;
			}
			return false;
		}
		if (Depth == 0)
		{
			Context.Result.bRootPackageRead = true;
		}
		else
		{
			// A renamed or moved entity leaves a redirector under its old name: nothing to load there. A package without entities can still
			// hold a removal to apply (a removal placeholder), so only one without either is skipped
			if (Contents.bHasRedirector && Contents.Entities.IsEmpty() && Contents.RemovalPlaceholders.IsEmpty())
			{
				UE_LOGF(LogEntityMetaData, Verbose, "Skipping redirector '%ls'", *PackageName.ToString());
				return false;
			}
			if (!Context.Store.IsExternalEntityPackage(Contents))
			{
				UE_LOGF(LogEntityMetaData, Verbose, "Skipping '%ls': none of its entities or removals belongs to an owner that saves its owned entities in their own packages", *PackageName.ToString());
				return false;
			}
		}
		Context.Store.ApplyPackage(Contents, Context.Changes);

		VisitOwnedEntityPackages(ExternalEntityOwners, Depth + 1, Context);
		return true;
	}

} // namespace Private

/**
 * Visits the external entity packages of InOwners (entities of InOutContext.Store, applied already, that save their owned entities in their own
 * packages): the packages of the folder the engine stores each owner's entities in (GetOwnedEntityPackageFolder), that folder only -- the
 * folder's subfolders belong to the owned entities' own owners, visited through those owners -- each package opened once. InOwners sharing
 * a folder (the top-level entities of the root package) list the folder once. A package holding only removal placeholders is applied too
 * (VisitPackage): an owner Truck_1 that removed its inherited child Trailer records the removal in a placeholder package in Truck_1's
 * folder, with no entity in it.
 */
void Private::VisitOwnedEntityPackages(TConstArrayView<FSoftObjectPath> InOwners, int32 InDepth, FScanContext& InOutContext)
{
	const FString RootPackagePath = InOutContext.RootPackageName.ToString();
	// The folders in the order the owners list them, each with the owners that store their owned entities in it
	TArray<FString> Folders;
	TMap<FString, TArray<FEntityMetaDataId>> OwnersByFolder;
	for (const FSoftObjectPath& OwnerPath : InOwners)
	{
		const FEntityMetaDataId Owner = InOutContext.Store.FindEntity(OwnerPath);
		const FString Folder = GetOwnedEntityPackageFolder(InOutContext.Store, Owner, InOutContext.RootPackageName);
		if (!Folder.IsEmpty())
		{
			Folders.AddUnique(Folder);
			OwnersByFolder.FindOrAdd(Folder).Add(Owner);
		}
	}

	for (const FString& Folder : Folders)
	{
		const FString Directory = InOutContext.RootDirectory + Folder.RightChop(RootPackagePath.Len());
		TArray<FString> Filenames;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::FindExternalPackageFiles);
			IFileManager::Get().FindFiles(Filenames, *(Directory / TEXT("*") + FPackageName::GetAssetPackageExtension()), /*Files*/ true, /*Directories*/ false);
		}
		Filenames.Sort();
		for (const FString& ChildFilename : Filenames)
		{
			const FName ChildPackageName(Folder / FPaths::GetBaseFilename(ChildFilename));
			// InOwners nested in another owner's packages may be listed with that owner: each package is visited once
			if (!InOutContext.VisitedPackages.Contains(ChildPackageName))
			{
				bool bReadFailed = false;
				VisitPackage(Directory / ChildFilename, ChildPackageName, InDepth, InOutContext, &bReadFailed);
				if (bReadFailed)
				{
					// What the package holds is unknown: an entity of one of the folder's owners may be missing. Those owners read Unavailable
					// (MetaDataUnreadable), not as if the package held nothing. The flag is not passed down: their children read from other
					// packages keep their own state. It is a scan-time issue of the owner, cleared when the owner's own package is applied again
					const TArray<FEntityMetaDataId>& Owners = OwnersByFolder.FindChecked(Folder);
					UE_LOGF(LogEntityMetaData, Warning, "External entity package '%ls' could not be read: the %d entities storing their owned entities in its folder read Unavailable until their own package is saved again or the world metadata is refreshed.", *ChildPackageName.ToString(), Owners.Num());
					if (InOutContext.Changes != nullptr)
					{
						InOutContext.Store.MarkUpdated(Owners, InOutContext.Changes);
					}
					for (const FEntityMetaDataId Owner : Owners)
					{
						InOutContext.Store.AddEntityIssue(Owner, EIssue::MetaDataUnreadable);
					}
				}
			}
		}
	}
}

void CollectLoadedEntityPackages(UPackage& Package, TArray<UPackage*>& OutPackages)
{
	OutPackages.Reset();
	OutPackages.Add(&Package);
	for (int32 Index = 0; Index < OutPackages.Num(); ++Index)
	{
		const UPackage* Current = OutPackages[Index];
		ForEachObjectWithPackage(Current, [Current, &OutPackages](UObject* Object)
		{
			// External entities are outered to an entity of this package flagged RF_HasDynamicImports and saved in their own package
			if (!Object->HasAnyFlags(RF_HasDynamicImports) || !Object->IsA<verse::entity>())
			{
				return true;
			}

			ForEachObjectWithOuter(Object, [Current, &OutPackages](UObject* Child)
			{
				if (Child->IsA<verse::entity>() && Child->IsPackageExternal() && Child->GetPackage() != Current)
				{
					OutPackages.AddUnique(Child->GetPackage());
				}
			}, EGetObjectsFlags::None, RF_Transient, EInternalObjectFlags::Garbage);
			return true;
		}, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
	}
}

bool ReadPackageContents(const FString& Filename, FName PackageName, const FScanOptions& Options, FPackageContents& OutContents,
	FScanResult* InOutResult, TArray<FSoftObjectPath>* OutExternalEntityOwners)
{
	// The class metadata the read asks for classes and the generated structs the read decodes into are the game thread's: parallel reads would have
	// to move the class requests out of the read first
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadPackageContents);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(PackageName);

	// Saves may write their files asynchronously; the header must be complete before it is read
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::WaitForAsyncFileWrites);
		UPackage::WaitForAsyncFileWrites();
	}

	OutContents.PackageName = PackageName;
	OutContents.bGatheredLive = false;
	OutContents.Entities.Reset();
	OutContents.RemovalPlaceholders.Reset();
	OutContents.bHasRedirector = false;

	FScanResult LocalResult;
	FScanResult& Result = InOutResult ? *InOutResult : LocalResult;

	FPackageReader Reader;
	if (!Reader.OpenPackageFile(PackageName.ToString(), Filename))
	{
		UE_LOGF(LogEntityMetaData, Warning, "Could not open '%ls' as a package", *Filename);
		return false;
	}

	if (PackageName == Result.RootPackageName)
	{
		Result.RootPackageFlags = Reader.GetPackageFileSummary().GetPackageFlags();
	}

	TArray<FObjectExport> Exports;
	TArray<FObjectImport> Imports;
	TMap<FSoftObjectPath, UE::Serialization::Private::FImportTypeHierarchy> TypeHierarchies;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadLinkerTables);
		if (!Reader.GetExports(Exports) || !Reader.GetImports(Imports))
		{
			UE_LOGF(LogEntityMetaData, Warning, "Could not read the linker tables of '%ls'", *PackageName.ToString());
			return false;
		}
		++Result.NumPackagesRead;

		// Optional: packages saved before import type hierarchies existed, or with none, have no section to read (the reader would
		// report them as unloadable); same test as FLinkerLoad
		const FPackageFileSummary& Summary = Reader.GetPackageFileSummary();
		if (Summary.ImportTypeHierarchiesCount > 0 && Summary.ImportTypeHierarchiesOffset > 0)
		{
			if (!Reader.ReadImportTypeHierarchies(TypeHierarchies))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Could not read the import type hierarchies of '%ls': entities of unloaded classes may be missing", *PackageName.ToString());
			}
		}
	}

	Private::FPackageReadContext Context(OutContents, Options, Result);

	// Entities among the exports, with their class; the CDO of a prefab package is a root by request.
	// Every class met here is resolved through the provider before any metadata struct of this package is read, so an entity's
	// class chain (its class, then that class's parent chain) is present when its own metadata gets read. Class reads the
	// provider triggers nest under this scope.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::FindEntityExports);
		// Exports share a handful of classes: each class path is built once, not once per export
		TMap<FPackageIndex, FSoftObjectPath> ClassObjectPaths;
		for (int32 ExportIdx = 0; ExportIdx < Exports.Num(); ++ExportIdx)
		{
			const FObjectExport& Export = Exports[ExportIdx];
			const FSoftObjectPath* ClassObjectPathPtr = ClassObjectPaths.Find(Export.ClassIndex);
			if (!ClassObjectPathPtr)
			{
				ClassObjectPathPtr = &ClassObjectPaths.Add(Export.ClassIndex, Private::BuildObjectPath(PackageName, Exports, Imports, Export.ClassIndex));
			}
			const FSoftObjectPath& ClassObjectPath = *ClassObjectPathPtr;
			const FTopLevelAssetPath ClassPath = ClassObjectPath.GetAssetPath();
			if (ClassPath == Private::ObjectRedirectorClassPath)
			{
				OutContents.bHasRedirector = true;
				continue;
			}
			const bool bClassDefaultRoot = Options.bRootAtClassDefaultObjects && (Export.ObjectFlags & RF_ClassDefaultObject) != 0
				&& Export.ClassIndex.IsExport();
			if (!bClassDefaultRoot && !Private::IsEntityClass(ClassPath, TypeHierarchies, Context))
			{
				continue;
			}

			const FSoftObjectPath ExportPath = Private::BuildObjectPath(PackageName, Exports, Imports, FPackageIndex::FromExport(ExportIdx));
			FPackageEntity& Entity = Context.FindOrAddEntity(ExportPath);
			Entity.ClassPath = ClassPath;
			// An export whose outer is an import lives in another package's object tree: this package saves it externally
			Entity.bExternalPackage = Export.OuterIndex.IsImport();
			Entity.bHasExternalChildren = (Export.ObjectFlags & RF_HasDynamicImports) != 0;
			if (Entity.bHasExternalChildren && OutExternalEntityOwners)
			{
				OutExternalEntityOwners->Add(ExportPath);
			}

			if (bClassDefaultRoot)
			{
				// A class default object is the class being read: its parent chain must be present first
				if (Result.ParentClassPath.IsNull())
				{
					Result.ParentClassPath = Private::GetParentClassPath(ClassObjectPath, TypeHierarchies);
					if (Result.ParentClassPath.IsNull())
					{
						Result.ParentClassPath = Private::GetParentClassPathFromAssetTags(Reader);
					}
					// A package saved cooked for editor has neither: the class export's super, which the linker loads as the class's parent. A
					// class index out of the export table (a damaged package) gives no parent, as BuildObjectPath gives no path for it
					if (Result.ParentClassPath.IsNull() && Exports.IsValidIndex(Export.ClassIndex.ToExport()) && !Exports[Export.ClassIndex.ToExport()].SuperIndex.IsNull())
					{
						Result.ParentClassPath = Private::BuildObjectPath(PackageName, Exports, Imports, Exports[Export.ClassIndex.ToExport()].SuperIndex).GetAssetPath();
					}
				}
				if (Options.ClassProvider && !Result.ParentClassPath.IsNull())
				{
					Options.ClassProvider->EnsureClassMetaData(Result.ParentClassPath);
				}
			}
			else if (Options.ClassProvider && !ClassPath.IsNull())
			{
				Options.ClassProvider->EnsureClassMetaData(ClassPath);
			}
		}
	}

	if (!Private::ReadRemovalPlaceholders(Reader, PackageName, Exports, Imports, OutContents))
	{
		return false;
	}

	Private::ReadStructuredMetadataInto(Reader, PackageName, Context);
	Private::CheckWrittenMarker(Context.bMarked, OutContents);
	Private::ReadExportClassesFromExportTable(PackageName, Exports, Imports, Context);
	Private::RemoveNotCreatedOwners(Private::PrepareContents(OutContents), OutExternalEntityOwners);
	Private::NoteRootPackageMetaData(PackageName, Context.bMarked, Result);

	int32 NumMetadataStructs = 0;
	int32 NumUnresolvedObjectPaths = 0;
	for (const FPackageEntity& Entity : OutContents.Entities)
	{
		NumMetadataStructs += Entity.Metadata.Num();
		for (const FPackageMetadataStruct& MetadataStruct : Entity.Metadata)
		{
			NumUnresolvedObjectPaths += MetadataStruct.UnresolvedObjectPaths.Num();
		}
	}
	Result.NumExports += Exports.Num();
	Result.NumEntities += OutContents.Entities.Num();
	Result.NumMetadataStructs += NumMetadataStructs;
	Result.NumUnresolvedObjectPaths += NumUnresolvedObjectPaths;
	UE_LOGF(LogEntityMetaData, Verbose, "Read '%ls': %d exports, %d imports, %d entities, %d metadata structs, %d unresolved object references",
		*PackageName.ToString(), Exports.Num(), Imports.Num(), OutContents.Entities.Num(), NumMetadataStructs, NumUnresolvedObjectPaths);
	return true;
}

bool ScanPackageMetaData(const FString& Filename, FName PackageName, const FScanOptions& Options, FEntityMetaDataStore& OutStore,
	FScanResult* OutResult)
{
	check(IsInGameThread());
	// The classes the scan asks for are held while it reads: what would drop them waits
	const FMetaDataUseScope UseScope;
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ScanPackageMetaData);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(PackageName);

	OutStore.Reset();

	Private::FScanContext Context(OutStore, Options, PackageName, FPaths::ChangeExtension(Filename, TEXT("")));
	Context.Result.RootPackageName = PackageName;
	const bool bReadPackage = Private::VisitPackage(Filename, PackageName, /*Depth*/ 0, Context);

	if (OutResult)
	{
		*OutResult = Context.Result;
	}

	UE_LOGF(LogEntityMetaData, Log, "Entity metadata of '%ls': %d entities (%d roots) with %d metadata structs in %d pools from %d packages"
		" (%d exports, %d unresolved object references), %ls bytes",
		*PackageName.ToString(), OutStore.Num(), OutStore.NumRoots(), OutStore.NumMetadataStructs(), OutStore.GetMetadataPools().Num(),
		Context.Result.NumPackagesRead, Context.Result.NumExports, Context.Result.NumUnresolvedObjectPaths,
		*FString::Printf(TEXT("%" SIZE_T_FMT), OutStore.GetAllocatedSize()));
	return bReadPackage;
}

bool ScanWorldPackageMetaData(const UPackage& WorldPackage, IEntityClassMetaDataProvider* ClassProvider, FEntityMetaDataStore& OutStore)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ScanWorldPackageMetaData);

	OutStore.Reset();

	// Whether the world has a file is the file's question: its loaded path is set by the load or the save that wrote it. The package
	// flags do not tell: a map created in the session keeps PKG_NewlyCreated after it is saved (until it is opened again), and its file
	// holds what was saved
	const FString PackageName = WorldPackage.GetName();
	FPackagePath PackagePath = WorldPackage.GetLoadedPath();
	bool bNoFile = PackagePath.IsEmpty() || FPackageName::IsTempPackage(PackageName);
	if (bNoFile)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "World package '%ls' has no file on disk, no entity metadata to scan", *PackageName);
		return false;
	}

	if (!FPackageName::DoesPackageExist(PackagePath, &PackagePath))
	{
		UE_LOGF(LogEntityMetaData, Verbose, "World package '%ls' was not found on disk, no entity metadata to scan", *PackageName);
		return false;
	}

	FScanOptions Options;
	Options.ClassProvider = ClassProvider;
	return ScanPackageMetaData(PackagePath.GetLocalFullPath(), WorldPackage.GetLoadedPath().GetPackageFName(), Options, OutStore);
}

bool IsEnabled()
{
	// Commandlets (builders, resave) create editor worlds by the hundreds and never look at their metadata
	return Private::bEnabled && !IsRunningCommandlet();
}

FOnEnabledChanged& OnEnabledChanged()
{
	static FOnEnabledChanged Event;
	return Event;
}

namespace Private
{
	/** Number of FScopedLoadExternalEntitiesForTests alive. */
	static int32 NumLoadExternalEntitiesForTestsScopes = 0;
}

FScopedLoadExternalEntitiesForTests::FScopedLoadExternalEntitiesForTests()
{
	check(IsInGameThread());
	++Private::NumLoadExternalEntitiesForTestsScopes;
}

FScopedLoadExternalEntitiesForTests::~FScopedLoadExternalEntitiesForTests()
{
	check(IsInGameThread());
	check(Private::NumLoadExternalEntitiesForTestsScopes > 0);
	--Private::NumLoadExternalEntitiesForTestsScopes;
}

bool ShouldLoadExternalEntitiesForTests()
{
	return Private::NumLoadExternalEntitiesForTestsScopes > 0;
}

void LogStore(const FEntityMetaDataStore& Store, const FString& Title)
{
	UE_LOGF(LogEntityMetaData, Display, "%ls: %d entities (%d roots), %d metadata structs in %d pools, %ls bytes",
		*Title, Store.Num(), Store.NumRoots(), Store.NumMetadataStructs(), Store.GetMetadataPools().Num(),
		*FString::Printf(TEXT("%" SIZE_T_FMT), Store.GetAllocatedSize()));

	Store.ForEachEntityDepthFirst([&Store](FEntityMetaDataId Id, int32 Depth)
	{
		const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
		const FEntityRecord& Record = Store.GetRecord(Id);
		UE_LOGF(LogEntityMetaData, Display, "%ls%ls (%ls) in %ls%ls",
			*Indent, *Record.Path.ToString(), *Store.GetClassPath(Id).ToString(), *Store.GetPackageName(Id).ToString(),
			Record.bHasExternalChildren ? TEXT(", has external children") : TEXT(""));

		for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
		{
			const UScriptStruct* Struct = Store.GetMetadataStruct(Ref);
			FString Text;
			Struct->ExportText(Text, Store.GetMetadata(Ref), nullptr, nullptr, PPF_None, nullptr);
			UE_LOGF(LogEntityMetaData, Display, "%ls  %ls %ls", *Indent, *Struct->GetStructPathName().ToString(), *Text);

			TArray<FSoftObjectPath> Unresolved;
			Store.GetUnresolvedObjectPaths(Id, Struct, Unresolved);
			for (const FSoftObjectPath& Path : Unresolved)
			{
				UE_LOGF(LogEntityMetaData, Display, "%ls    unresolved object reference: %ls", *Indent, *Path.ToString());
			}
		}
	});
}

FString GetOwnedEntityPackageFolder(const FEntityMetaDataStore& InStore, FEntityMetaDataId InOwner, FName InRootPackageName)
{
	if (!InStore.IsValid(InOwner) || InRootPackageName.IsNone())
	{
		return FString();
	}
	FEntityMetaDataId TopLevel = InOwner;
	for (FEntityMetaDataId Parent = InStore.GetParent(InOwner); Parent.IsSet(); Parent = InStore.GetParent(Parent))
	{
		TopLevel = Parent;
	}
	const FString OwnerSubPath = InStore.GetEntityPath(InOwner).GetSubPathString();
	const FString TopLevelSubPath = InStore.GetEntityPath(TopLevel).GetSubPathString();
	// The top-level entity can be the asset itself (a prefab's class default object, a path without a sub path): InOwner's path under the
	// top-level entity is then InOwner's whole sub path
	const bool bBelowTopLevel = TopLevelSubPath.IsEmpty() ? !OwnerSubPath.IsEmpty() : OwnerSubPath.StartsWith(TopLevelSubPath + TEXT("."));
	if (TopLevel == InOwner || !bBelowTopLevel)
	{
		// The top-level entity's owned entities are saved under the root package's own folder
		return InRootPackageName.ToString();
	}
	const FString BelowTopLevel = TopLevelSubPath.IsEmpty() ? OwnerSubPath : OwnerSubPath.RightChop(TopLevelSubPath.Len() + 1);
	return InRootPackageName.ToString() / BelowTopLevel.Replace(TEXT("."), TEXT("/"));
}

void UpdateStoreFromOwnedEntityPackages(FName InRootPackageName, TConstArrayView<FSoftObjectPath> InOwners, const FScanOptions& InOptions, FEntityMetaDataStore& InOutStore, FEntityMetaDataChanges* InOutChanges)
{
	check(IsInGameThread());
	// Changes a world store: never from inside a read of the store (UEntityWorldMetaData::UpdateStoreFromSavedPackage calls
	// UpdateStoreFromOwnedEntityPackages)
	ensureMsgf(!Generated::IsMetaDataInUse(), TEXT("UpdateStoreFromOwnedEntityPackages while entity metadata is in use"));
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::UpdateStoreFromOwnedEntityPackages);

	// Outermost first: the packages of an owner nested in another owner's packages are visited with the other owner's packages
	TArray<FSoftObjectPath> Sorted(InOwners);
	Sorted.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.ToString().Len() < B.ToString().Len(); });
	Private::FScanContext Context(InOutStore, InOptions, InRootPackageName, FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(InRootPackageName.ToString())));
	Context.Changes = InOutChanges;
	Private::VisitOwnedEntityPackages(Sorted, /*Depth*/ 1, Context);
	UE_LOGF(LogEntityMetaData, Verbose, "Read the owned entity packages of %d owners of '%ls': %d packages", Sorted.Num(), *InRootPackageName.ToString(), Context.Result.NumPackagesRead);
}

bool ReadRedirectorDestination(const FString& InFilename, FName InObjectName, FSoftObjectPath& OutDestination)
{
	static const FName NAME_DestinationObject(TEXT("DestinationObject"));

	FPackageReader Reader;
	if (!Reader.OpenPackageFile(InFilename))
	{
		return false;
	}
	TArray<FAssetData*> AssetDatas;
	// The reader allocates every entry (FPackageReader::ReadAssetRegistryData): freed on every path out, also when the read fails part way
	ON_SCOPE_EXIT
	{
		for (FAssetData* AssetData : AssetDatas)
		{
			delete AssetData;
		}
	};
	bool bIsCookedWithoutAssetData = false;
	if (!Reader.ReadAssetRegistryData(AssetDatas, bIsCookedWithoutAssetData))
	{
		return false;
	}
	const FTopLevelAssetPath RedirectorClassPath = UObjectRedirector::StaticClass()->GetClassPathName();
	for (FAssetData* AssetData : AssetDatas)
	{
		if (AssetData->AssetClassPath != RedirectorClassPath || AssetData->AssetName != InObjectName)
		{
			continue;
		}
		FString DestinationText;
		if (AssetData->GetTagValue(NAME_DestinationObject, DestinationText))
		{
			// An invalid destination is not a find
			OutDestination = FSoftObjectPath(FPackageName::ExportTextPathToObjectPath(DestinationText));
			if (OutDestination.IsValid())
			{
				return true;
			}
		}
	}
	return false;
}

} // namespace UE::EntityMetaData
