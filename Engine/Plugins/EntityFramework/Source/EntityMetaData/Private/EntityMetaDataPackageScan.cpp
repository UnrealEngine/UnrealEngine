// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataPackageScan.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/PackageReader.h"
#include "AssetRegistry/PackageStructuredMetadataReader.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Entity.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataStore.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/ImportTypeHierarchy.h"
#include "UObject/Class.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageOffsetTableBuilder.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace UE::EntityMetaData
{

namespace Private
{
	// Off until something consumes the metadata: otherwise every map open pays for a scan nothing reads
	static bool bEnabled = false;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("SceneGraph.EntityMetaData.Enabled"),
		bEnabled,
		TEXT("Creates UEntityClassMetaData and UEntityWorldMetaData, which read the entity metadata of prefabs and editor worlds from the")
		TEXT(" package headers on disk. Takes effect for the editor at startup and for a world when it is loaded. Never in commandlets.")
	);

	// Guards the recursion over nested external entity packages; the entity hierarchy is never this deep in practice
	constexpr int32 MaxScanDepth = 32;

	static const FName NAME_EntityTypeName(TEXT("entity"));
	static const FName NAME_ParentClassTag(TEXT("ParentClass"));

	/**
	 * Whether an editor save writes the package structured metadata: only along with the package offset table that locates it, as
	 * SavePackage decides it (save.PackageOffsetTableEnabled, off by default).
	 */
	static bool DoesSaveWritePackageStructuredMetadata()
	{
#if WITH_OFFSET_TABLE
		static const IConsoleVariable* TableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
		return TableCVar && TableCVar->GetBool();
#else
		return false;
#endif
	}

	static const FTopLevelAssetPath ObjectRedirectorClassPath(TEXT("/Script/CoreUObject"), TEXT("ObjectRedirector"));

	struct FScanContext
	{
		FEntityMetaDataStore& Store;
		const FScanOptions& Options;
		FScanResult Result;
		TSet<FName> VisitedPackages;
		/** The scanned (root) package: every external entity package of its tree is named, and stored, under it. */
		FString RootPackageName;
		/** The root package's file without its extension: the folder its external entity packages are stored under. */
		FString RootDirectory;

		FScanContext(FEntityMetaDataStore& InStore, const FScanOptions& InOptions, FName InRootPackageName, const FString& RootFilename)
			: Store(InStore)
			, Options(InOptions)
			, RootPackageName(InRootPackageName.ToString())
			, RootDirectory(FPaths::ChangeExtension(RootFilename, TEXT("")))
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

	/** Objects a package saves, collected up front: callers may create objects, which the package iteration does not allow. */
	static TArray<UObject*> GetSavedObjects(const UPackage& Package)
	{
		TArray<UObject*> Objects;
		GetObjectsWithPackage(&Package, Objects, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
		return Objects;
	}

	/**
	 * Folder, relative to the root package's, of the packages an entity saves its external children in: the entity's path below
	 * its top-level entity (the last ancestor whose outer is still an entity), '.' turned into '/'; empty for a top-level entity,
	 * whose external children are stored directly in the root package's folder. The naming UE::EntityPackage::GetEntityPackageName
	 * gives those packages, so in-package children owning external entities get their own nested folder. The ancestors are
	 * looked up in the store, which already holds every package visited above the owner.
	 */
	static FString GetExternalChildrenFolder(const FSoftObjectPath& OwnerPath, const FEntityMetaDataStore& Store)
	{
		FSoftObjectPath TopLevelPath = OwnerPath;
		for (FSoftObjectPath OuterPath = FEntityMetaDataStore::GetOuterPath(OwnerPath); !OuterPath.IsNull(); OuterPath = FEntityMetaDataStore::GetOuterPath(OuterPath))
		{
			if (!Store.FindEntity(OuterPath).IsSet())
			{
				break;
			}
			TopLevelPath = OuterPath;
		}

		const FString& OwnerSubPath = OwnerPath.GetSubPathString();
		const FString& TopLevelSubPath = TopLevelPath.GetSubPathString();
		if (OwnerSubPath.Len() <= TopLevelSubPath.Len())
		{
			return FString();
		}
		return OwnerSubPath.Mid(TopLevelSubPath.Len() + 1).Replace(TEXT("."), TEXT("/"));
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
				delete AssetData;
			}
		}
		return ParentClassPath;
	}

	static void ReadStructuredMetadataInto(FPackageReader& Reader, FName PackageName, FPackageReadContext& Context)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadStructuredMetadata);

		// The reader appends to this array on every read; it is emptied before each one so each metadata struct gets its own paths
		TArray<FSoftObjectPath> UnresolvedObjectPaths;

		UE::PackageStructuredMetadata::FReader MetadataReader;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::OpenStructuredMetadataReader);
			if (!UE::PackageStructuredMetadata::OpenReader(Reader, MetadataReader))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Could not read the package structured metadata of '%ls'", *PackageName.ToString());
				return;
			}
		}

		const TConstArrayView<UE::PackageStructuredMetadata::FReader::FEntryInfo> Entries = MetadataReader.GetEntries();
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			const UE::PackageStructuredMetadata::FReader::FEntryInfo& Entry = Entries[EntryIndex];
			if (!Entry.Struct || Entry.ObjectPath.IsNull())
			{
				if (!Entry.Struct)
				{
					// Data the package holds and the store loses: once per struct, as a renamed struct without a redirect hits every package
					static TSet<FTopLevelAssetPath> ReportedStructPaths;
					bool bAlreadyReported = false;
					ReportedStructPaths.Add(Entry.StructPath, &bAlreadyReported);
					UE_CLOGF(!bAlreadyReported, LogEntityMetaData, Warning,
						"Skipping structured metadata entries of unknown struct %ls (first in '%ls'); a renamed struct needs a StructRedirect",
						*Entry.StructPath.ToString(), *PackageName.ToString());
				}
				UE_LOGF(LogEntityMetaData, Verbose, "Skipping structured metadata entry %ls of '%ls': unknown struct %ls",
					*Entry.ObjectPath.ToString(), *PackageName.ToString(), *Entry.StructPath.ToString());
				continue;
			}

			// A payload that failed to read holds defaults or a partial read, never what was saved: it is dropped, not kept
			FInstancedStruct Value;
			Value.InitializeAs(Entry.Struct);
			UnresolvedObjectPaths.Reset();
			bool bRead = MetadataReader.ReadEntry(EntryIndex, Value.GetMutableMemory(), &UnresolvedObjectPaths);
			if (bRead && Context.Options.bLoadReferencedObjects && !UnresolvedObjectPaths.IsEmpty())
			{
				// The reader never loads: load what it could not find, then read again so the references resolve
				for (const FSoftObjectPath& UnresolvedPath : UnresolvedObjectPaths)
				{
					UnresolvedPath.TryLoad();
				}
				Value.InitializeAs(Entry.Struct);
				UnresolvedObjectPaths.Reset();
				bRead = MetadataReader.ReadEntry(EntryIndex, Value.GetMutableMemory(), &UnresolvedObjectPaths);
			}
			if (!bRead)
			{
				UE_LOGF(LogEntityMetaData, Warning, "Could not read structured metadata payload %ls (%ls) of '%ls'",
					*Entry.ObjectPath.ToString(), *Entry.StructPath.ToString(), *PackageName.ToString());
				continue;
			}

			// Metadata objects are entities by construction (components write into their entity's context)
			TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::AddMetadata);
			FPackageEntity& Entity = Context.FindOrAddEntity(Entry.ObjectPath);
			FPackageMetadataStruct& MetadataStruct = Entity.Metadata.AddDefaulted_GetRef();
			MetadataStruct.Value = MoveTemp(Value);
			MetadataStruct.UnresolvedObjectPaths = MoveTemp(UnresolvedObjectPaths);
		}
	}

	/**
	 * Reads a package, applies it, then visits the packages of the entities it owns externally. Owners is null for the root
	 * package; for an external entity package found in a folder, the owners that folder belongs to: the package is applied
	 * only if one of its entities is outered to one of them, as its own tables say. Returns whether the package was applied;
	 * its external entity packages are visited on a best-effort basis.
	 */
	static bool VisitPackage(const FString& Filename, FName PackageName, const TSet<FSoftObjectPath>* Owners, int32 Depth, FScanContext& Context)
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
			return false;
		}

		if (Owners)
		{
			// A renamed or moved entity leaves a redirector under its old name: nothing to load there
			if (Contents.bHasRedirector && Contents.Entities.IsEmpty())
			{
				UE_LOGF(LogEntityMetaData, Verbose, "Skipping redirector '%ls'", *PackageName.ToString());
				return false;
			}

			// The folder only names the owner; the package's outer, as the loader resolves it, decides
			const bool bOuteredToOwner = Contents.Entities.ContainsByPredicate([Owners](const FPackageEntity& Entity)
			{
				return Entity.bExternalPackage && Owners->Contains(FEntityMetaDataStore::GetOuterPath(Entity.Path));
			});
			if (!bOuteredToOwner)
			{
				UE_LOGF(LogEntityMetaData, Warning, "Skipping '%ls': stored with the external entities of '%ls' but outered to none of them",
					*PackageName.ToString(), *Owners->Array()[0].ToString());
				return false;
			}
		}
		Context.Store.ApplyPackage(Contents);

		// Exports that own externally saved entities: their children are the packages in the folder their path names. Owners
		// sharing a folder (top-level entities all use the root package's) list it once.
		TMap<FString, TSet<FSoftObjectPath>> OwnersByFolder;
		for (const FSoftObjectPath& OwnerPath : ExternalEntityOwners)
		{
			OwnersByFolder.FindOrAdd(GetExternalChildrenFolder(OwnerPath, Context.Store)).Add(OwnerPath);
		}
		for (const TPair<FString, TSet<FSoftObjectPath>>& Folder : OwnersByFolder)
		{
			const FString Directory = Folder.Key.IsEmpty() ? Context.RootDirectory : Context.RootDirectory / Folder.Key;
			const FString PackagePath = Folder.Key.IsEmpty() ? Context.RootPackageName : Context.RootPackageName / Folder.Key;

			// Only this folder: its subfolders belong to the external children's own children
			TArray<FString> Filenames;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::FindExternalPackageFiles);
				IFileManager::Get().FindFiles(Filenames, *(Directory / TEXT("*") + FPackageName::GetAssetPackageExtension()), /*Files*/ true, /*Directories*/ false);
			}
			Filenames.Sort();
			for (const FString& ChildFilename : Filenames)
			{
				VisitPackage(Directory / ChildFilename, FName(PackagePath / FPaths::GetBaseFilename(ChildFilename)), &Folder.Value, Depth + 1, Context);
			}
		}
		return true;
	}
} // namespace Private

const UPackage* FindCleanLoadedPackage(FName PackageName)
{
	const UPackage* Package = FindObjectFast<UPackage>(nullptr, PackageName);
	if (!Package || !Package->IsFullyLoaded() || Package->IsDirty() || Package->HasAnyPackageFlags(PKG_NewlyCreated))
	{
		return nullptr;
	}

	const FName LoadedPackageName = Package->GetLoadedPath().GetPackageFName();
	return LoadedPackageName.IsNone() || LoadedPackageName == PackageName ? Package : nullptr;
}

void GatherLivePackageContents(const UPackage& Package, FName PackageName, const FScanOptions& Options, FPackageContents& OutContents,
	FScanResult* InOutResult, TArray<FSoftObjectPath>* OutExternalEntityOwners)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::GatherLivePackageContents);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(PackageName);

	OutContents.PackageName = PackageName;
	OutContents.Entities.Reset();
	OutContents.bGatheredLive = true;

	FScanResult LocalResult;
	FScanResult& Result = InOutResult ? *InOutResult : LocalResult;

	const TArray<UObject*> Objects = Private::GetSavedObjects(Package);
	Private::FPackageReadContext Context(OutContents, Options, Result);

	// Entities with their class, as the export table gives them; every class is resolved through the provider before any
	// metadata struct is gathered, like the disk read does
	for (const UObject* Object : Objects)
	{
		const bool bClassDefaultRoot = Options.bRootAtClassDefaultObjects && Object->HasAnyFlags(RF_ClassDefaultObject)
			&& Object->GetClass()->GetPackage() == &Package;
		if (!bClassDefaultRoot && !Object->IsA<verse::entity>())
		{
			continue;
		}

		FPackageEntity& Entity = Context.FindOrAddEntity(FSoftObjectPath(Object));
		Entity.ClassPath = Object->GetClass()->GetClassPathName();
		Entity.bExternalPackage = Object->IsPackageExternal();
		Entity.bHasExternalChildren = Object->HasAnyFlags(RF_HasDynamicImports);
		if (Entity.bHasExternalChildren && OutExternalEntityOwners)
		{
			OutExternalEntityOwners->Add(Entity.Path);
		}

		if (bClassDefaultRoot)
		{
			const UClass* SuperClass = Object->GetClass()->GetSuperClass();
			if (Result.ParentClassPath.IsNull() && SuperClass)
			{
				Result.ParentClassPath = SuperClass->GetClassPathName();
			}
			if (Options.ClassProvider && !Result.ParentClassPath.IsNull())
			{
				Options.ClassProvider->EnsureClassMetaData(Result.ParentClassPath);
			}
		}
		else if (Options.ClassProvider)
		{
			Options.ClassProvider->EnsureClassMetaData(Entity.ClassPath);
		}
	}

	// Only what the file holds: SavePackage writes no structured metadata without the package offset table that locates it
	if (!Private::DoesSaveWritePackageStructuredMetadata())
	{
		return;
	}

	// The same hooks SavePackage calls on every export; the copies they add hold live object references
	UE::PackageStructuredMetadata::FBuilder Builder;
	for (const UObject* Object : Objects)
	{
		FPackageStructuredMetadataContext MetadataContext(Object, &Package, Builder);
		Object->GetClass()->CallGetPackageStructuredMetadata(MetadataContext);
	}
	for (UE::PackageStructuredMetadata::FBuilder::FPending& Pending : Builder.GetPending())
	{
		if (Pending.Object && Pending.Value.IsValid())
		{
			FPackageEntity& Entity = Context.FindOrAddEntity(FSoftObjectPath(Pending.Object));
			Entity.Metadata.AddDefaulted_GetRef().Value = MoveTemp(Pending.Value);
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

	FScanResult LocalResult;
	FScanResult& Result = InOutResult ? *InOutResult : LocalResult;

	FPackageReader Reader;
	TArray<FObjectExport> Exports;
	TArray<FObjectImport> Imports;
	TMap<FSoftObjectPath, UE::Serialization::Private::FImportTypeHierarchy> TypeHierarchies;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ReadPackageHeader);
		if (!Reader.OpenPackageFile(Filename))
		{
			UE_LOGF(LogEntityMetaData, Warning, "Could not open '%ls' as a package", *Filename);
			return false;
		}
		++Result.NumPackagesRead;

		if (!Reader.GetExports(Exports) || !Reader.GetImports(Imports))
		{
			UE_LOGF(LogEntityMetaData, Warning, "Could not read the linker tables of '%ls'", *PackageName.ToString());
			return false;
		}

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

	Private::ReadStructuredMetadataInto(Reader, PackageName, Context);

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
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ScanPackageMetaData);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(PackageName);

	OutStore.Reset();

	Private::FScanContext Context(OutStore, Options, PackageName, Filename);
	const bool bReadPackage = Private::VisitPackage(Filename, PackageName, /*Owners*/ nullptr, /*Depth*/ 0, Context);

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
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ScanWorldPackageMetaData);

	OutStore.Reset();

	const FString PackageName = WorldPackage.GetName();
	FPackagePath PackagePath = WorldPackage.GetLoadedPath();
	if (PackagePath.IsEmpty() || FPackageName::IsTempPackage(PackageName) || WorldPackage.HasAnyPackageFlags(PKG_NewlyCreated))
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

} // namespace UE::EntityMetaData
