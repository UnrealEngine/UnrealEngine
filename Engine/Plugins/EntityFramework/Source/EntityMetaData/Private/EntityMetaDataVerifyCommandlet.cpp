// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataVerifyCommandlet.h"

#include "Algo/StableSort.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataCompare.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataStore.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "UObject/Class.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMetaDataVerifyCommandlet)

namespace UE::EntityMetaData::Private
{
	struct FVerifyOptions
	{
		FCompareOptions Compare;
		bool bInitWorld = true;
		/** Keep the files the loaded map was saved to. */
		bool bKeepSaved = false;
		/** Log the prefab chain of every entity, not only of the ones that differ. */
		bool bDumpPrefabChains = false;
		/** With bDumpPrefabChains, only the entities whose path contains this text; all of them when empty. */
		FString PrefabChainFilter;
	};

	/** Adds the store's metadata types and the objects its metadata references: the read loads meshes and materials. */
	static void AddStoreReferences(FEntityMetaDataStore& Store, FReferenceCollector& Collector)
	{
		Store.AddReferencedObjects(Collector, nullptr);
		for (const FMetadataPool& Pool : Store.GetMetadataPools())
		{
			for (int32 Index = 0; Index < Pool.Count; ++Index)
			{
				Collector.AddPropertyReferencesWithStructARO(Pool.Struct, const_cast<void*>(Pool.Get(Index)));
			}
		}
	}

	/** A prefab read from its package file, and from the loaded prefab saved and read back like the map: one level of a prefab chain. */
	struct FPrefabMetaData
	{
		FTopLevelAssetPath ClassPath;
		/** The parent prefab class, or the native or Verse class the prefab derives from. */
		FTopLevelAssetPath ParentClassPath;
		/** Root of the template tree. */
		FSoftObjectPath ClassDefaultPath;
		FEntityMetaDataStore Read;
		FEntityMetaDataStore Loaded;
	};

	/** The prefabs of the prefab chains, read on first use and kept for the map; cached negatives for classes that are not prefabs. */
	class FPrefabChainContext
	{
	public:
		FPrefabChainContext(const FString& InTempDirectory, const FScanOptions& InReadOptions, FStringBuilderBase& InReport)
			: TempDirectory(InTempDirectory)
			, ReadOptions(InReadOptions)
			, Report(InReport)
		{}

		const FPrefabMetaData* Find(const FTopLevelAssetPath& ClassPath);

		void AddReferencedObjects(FReferenceCollector& Collector)
		{
			for (TPair<FTopLevelAssetPath, TUniquePtr<FPrefabMetaData>>& Pair : Prefabs)
			{
				if (Pair.Value)
				{
					AddStoreReferences(Pair.Value->Read, Collector);
					AddStoreReferences(Pair.Value->Loaded, Collector);
				}
			}
		}

		void Reset()
		{
			Prefabs.Reset();
		}

	private:
		FString TempDirectory;
		FScanOptions ReadOptions;
		FStringBuilderBase& Report;
		TMap<FTopLevelAssetPath, TUniquePtr<FPrefabMetaData>> Prefabs;
	};

	class FStoreReferences : public FGCObject
	{
	public:
		FStoreReferences(FEntityMetaDataStore& InRead, FEntityMetaDataStore& InLoaded)
			: Read(InRead)
			, Loaded(InLoaded)
		{}

		void SetPrefabs(FPrefabChainContext* InPrefabs)
		{
			Prefabs = InPrefabs;
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			AddStoreReferences(Read, Collector);
			AddStoreReferences(Loaded, Collector);
			if (Prefabs)
			{
				Prefabs->AddReferencedObjects(Collector);
			}
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("UEntityMetaDataVerifyCommandlet");
		}

	private:
		FEntityMetaDataStore& Read;
		FEntityMetaDataStore& Loaded;
		FPrefabChainContext* Prefabs = nullptr;
	};

	/** The maps of -Maps (separated by +) and of the -MapList file. False when the list file cannot be read. */
	static bool ParseMaps(const FString& Maps, const FString& MapList, TArray<FString>& OutMaps)
	{
		Maps.ParseIntoArray(OutMaps, TEXT("+"));

		if (!MapList.IsEmpty())
		{
			TArray<FString> Lines;
			if (!FFileHelper::LoadFileToStringArray(Lines, *MapList))
			{
				UE_LOGF(LogEntityMetaData, Error, "Could not read the map list '%ls'", *MapList);
				return false;
			}

			for (FString& Line : Lines)
			{
				Line.TrimStartAndEndInline();
				if (!Line.IsEmpty() && !Line.StartsWith(TEXT("#")) && !Line.StartsWith(TEXT(";")))
				{
					OutMaps.Add(MoveTemp(Line));
				}
			}
		}
		return true;
	}

	/** Long package name and file of a map given as a file under a mounted root, a long package name, an object path or a short name. */
	static bool ResolveMap(const FString& Map, FName& OutPackageName, FString& OutFilename)
	{
		FString LongPackageName;
		if (FPaths::FileExists(Map))
		{
			FString Reason;
			if (!FPackageName::TryConvertFilenameToLongPackageName(Map, LongPackageName, &Reason))
			{
				UE_LOGF(LogEntityMetaData, Error, "'%ls' is not under a mounted content root: %ls", *Map, *Reason);
				return false;
			}
		}
		else
		{
			LongPackageName = FPackageName::ObjectPathToPackageName(Map);
			if (!FPackageName::IsValidLongPackageName(LongPackageName) && !FPackageName::SearchForPackageOnDisk(Map, &LongPackageName))
			{
				return false;
			}
		}

		FString Filename;
		if (!FPackageName::DoesPackageExist(LongPackageName, &Filename))
		{
			return false;
		}

		OutPackageName = FName(LongPackageName);
		OutFilename = FPaths::ConvertRelativePathToFull(Filename);
		return true;
	}

	/** A loaded map or prefab package, rooted while it is verified. */
	struct FLoadedPackage
	{
		UPackage* Package = nullptr;
		/** Null for a prefab package. */
		UWorld* World = nullptr;
		/** What SavePackage is given as the package's asset: the world, or the prefab asset. */
		UObject* Asset = nullptr;
	};

	/**
	 * Loads a map or a prefab package. A map's world is initialized the way the editor does unless told otherwise, so components
	 * are in their editor state.
	 */
	static bool LoadEntityPackage(FName PackageName, bool bInitWorld, FLoadedPackage& OutLoaded)
	{
		UPackage* Package = LoadPackage(nullptr, *PackageName.ToString(), LOAD_None);
		if (!Package)
		{
			return false;
		}

		Package->AddToRoot();
		OutLoaded.Package = Package;
		OutLoaded.World = UWorld::FindWorldInPackage(Package);
		OutLoaded.Asset = OutLoaded.World ? OutLoaded.World : Package->FindAssetInPackage();

		UWorld* World = OutLoaded.World;
		if (World && bInitWorld && !World->bIsWorldInitialized)
		{
			World->WorldType = EWorldType::Editor;

			UWorld::InitializationValues IVS;
			IVS.RequiresHitProxies(false);
			IVS.ShouldSimulatePhysics(false);
			IVS.EnableTraceCollision(false);
			IVS.CreateNavigation(false);
			IVS.CreateAISystem(false);
			IVS.AllowAudioPlayback(false);
			IVS.CreatePhysicsScene(true);

			World->InitWorld(IVS);
			World->PersistentLevel->UpdateModelComponents();
			World->UpdateWorldComponents(/*bRerunConstructionScripts*/ true, /*bCurrentLevelOnly*/ false);
		}

		// External entities saved before dynamic import injection still load asynchronously
		FlushAsyncLoading();
		return true;
	}

	static void UnloadEntityPackage(const FLoadedPackage& Loaded)
	{
		if (Loaded.World && Loaded.World->bIsWorldInitialized)
		{
			Loaded.World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		}
		Loaded.Package->RemoveFromRoot();
		CollectGarbage(RF_NoFlags);
	}

	/**
	 * The loaded side through the real save: every loaded entity package (the map or prefab package and its external entity
	 * packages) is saved under TempDirectory, under its own name, and the files are read back like the package's own files.
	 * Returns false when a package failed to save or read.
	 */
	static bool ReadSavedLoadedPackage(const FLoadedPackage& Loaded, const FString& TempDirectory, const FScanOptions& ReadOptions, FEntityMetaDataStore& OutStore)
	{
		OutStore.Reset();

		TArray<UPackage*> Packages;
		CollectLoadedEntityPackages(*Loaded.Package, Packages);

		bool bSuccess = true;
		for (UPackage* Package : Packages)
		{
			const FName PackageName = GetPackageIdentityName(*Package);
			const bool bRootPackage = Package == Loaded.Package;
			const FString Extension = bRootPackage && Loaded.World ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension();
			const FString Filename = TempDirectory / PackageName.ToString().RightChop(1) + Extension;

			// A path outside the mounted roots: the package keeps its loaded path, and the flags keep its dirty state and GUID
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.SaveFlags = SAVE_KeepDirty | SAVE_KeepPersistentGUID | SAVE_BulkDataByReference;
			SaveArgs.Error = GWarn;
			SaveArgs.bSlowTask = false;
			UObject* Asset = bRootPackage ? Loaded.Asset : nullptr;
			const FSavePackageResultStruct Result = GEditor ? GEditor->Save(Package, Asset, *Filename, SaveArgs) : UPackage::Save(Package, Asset, *Filename, SaveArgs);
			if (Result.Result != ESavePackageResult::Success)
			{
				UE_LOGF(LogEntityMetaData, Error, "Could not save '%ls' to '%ls'", *PackageName.ToString(), *Filename);
				bSuccess = false;
				continue;
			}

			FPackageContents Contents;
			if (!ReadPackageContents(Filename, PackageName, ReadOptions, Contents))
			{
				UE_LOGF(LogEntityMetaData, Error, "Could not read back '%ls' from '%ls'", *PackageName.ToString(), *Filename);
				bSuccess = false;
				continue;
			}
			OutStore.ApplyPackage(Contents);
		}

		UE_LOGF(LogEntityMetaData, Log, "Entity metadata of loaded '%ls', saved to '%ls': %d entities (%d roots) with %d metadata structs from %d packages", *GetPackageIdentityName(*Loaded.Package).ToString(), *TempDirectory, OutStore.Num(), OutStore.NumRoots(),
			OutStore.NumMetadataStructs(), Packages.Num());
		return bSuccess;
	}

	/** One line per property of an entity: class, parent, package and flags, then each metadata struct as text, sorted by struct path, then the unresolved references. */
	static TArray<FString> DescribeEntity(const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
	{
		const FEntityRecord& Record = Store.GetRecord(Id);
		const FTopLevelAssetPath& ClassPath = Store.GetClassPath(Id);
		const FEntityMetaDataId ParentId = Store.GetParent(Id);
		FString Flags;
		if (Record.bExternalPackage)
		{
			Flags += TEXT(" ExternalPackage");
		}
		if (Record.bHasExternalChildren)
		{
			Flags += TEXT(" HasExternalChildren");
		}

		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("class %s, parent %s, package %s, flags%s"), ClassPath.IsNull() ? TEXT("unknown") : *ClassPath.ToString(),
			ParentId.IsSet() ? *Store.GetEntityPath(ParentId).ToString() : TEXT("none"), *Store.GetPackageName(Id).ToString(), Flags.IsEmpty() ? TEXT(" none") : *Flags));

		TArray<FString> MetadataLines;
		TArray<const UScriptStruct*> Structs;
		for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
		{
			const UScriptStruct* Struct = Store.GetMetadataStruct(Ref);
			FString Text;
			Struct->ExportText(Text, Store.GetMetadata(Ref), /*Defaults*/ nullptr, /*OwnerObject*/ nullptr, PPF_None, /*ExportRootScope*/ nullptr);
			MetadataLines.Add(Struct->GetStructPathName().ToString() + TEXT(": ") + Text);
			Structs.AddUnique(Struct);
		}
		// By struct path; metadata of the same struct keeps its order, like the comparison pairs them
		Algo::StableSort(MetadataLines, [](const FString& A, const FString& B)
		{
			return A.Left(A.Find(TEXT(": "))).Compare(B.Left(B.Find(TEXT(": "))), ESearchCase::CaseSensitive) < 0;
		});
		Lines.Append(MetadataLines);

		TArray<FString> UnresolvedLines;
		for (const UScriptStruct* Struct : Structs)
		{
			TArray<FSoftObjectPath> Unresolved;
			Store.GetUnresolvedObjectPaths(Id, Struct, Unresolved);
			for (const FSoftObjectPath& Path : Unresolved)
			{
				UnresolvedLines.Add(Struct->GetStructPathName().ToString() + TEXT(" unresolved: ") + Path.ToString());
			}
		}
		UnresolvedLines.Sort([](const FString& A, const FString& B)
		{
			return A.Compare(B, ESearchCase::CaseSensitive) < 0;
		});
		Lines.Append(UnresolvedLines);
		return Lines;
	}

	const FPrefabMetaData* FPrefabChainContext::Find(const FTopLevelAssetPath& ClassPath)
	{
		if (const TUniquePtr<FPrefabMetaData>* Cached = Prefabs.Find(ClassPath))
		{
			return Cached->Get();
		}
		TUniquePtr<FPrefabMetaData>& Entry = Prefabs.Add(ClassPath);

		const FName PackageName = ClassPath.GetPackageName();
		FString Filename;
		if (ClassPath.IsNull() || FPackageName::IsScriptPackage(PackageName.ToString()) || !FPackageName::DoesPackageExist(PackageName.ToString(), &Filename))
		{
			return nullptr;
		}

		TUniquePtr<FPrefabMetaData> Prefab = MakeUnique<FPrefabMetaData>();
		Prefab->ClassPath = ClassPath;
		FScanOptions PrefabReadOptions = ReadOptions;
		PrefabReadOptions.bRootAtClassDefaultObjects = true;
		FScanResult Result;
		if (!ScanPackageMetaData(FPaths::ConvertRelativePathToFull(Filename), PackageName, PrefabReadOptions, Prefab->Read, &Result) || Prefab->Read.NumRoots() == 0)
		{
			return nullptr;
		}
		Prefab->ParentClassPath = Result.ParentClassPath;
		Prefab->Read.ForEachRoot([&Prefab](FEntityMetaDataId Root)
		{
			Prefab->ClassDefaultPath = Prefab->Read.GetEntityPath(Root);
		});

		// The prefab is loaded with the map that instances it; saved and read back the same way as the map
		if (UPackage* Package = FindObject<UPackage>(nullptr, *PackageName.ToString()))
		{
			FLoadedPackage LoadedPrefab;
			LoadedPrefab.Package = Package;
			LoadedPrefab.Asset = Package->FindAssetInPackage();
			if (!ReadSavedLoadedPackage(LoadedPrefab, TempDirectory, PrefabReadOptions, Prefab->Loaded))
			{
				UE_LOGF(LogEntityMetaData, Error, "Prefab '%ls' failed to save or read back", *ClassPath.ToString());
				Report.Appendf(TEXT("  Prefab '%s' failed to save or read back, see the errors above\n"), *ClassPath.ToString());
			}
		}
		else
		{
			Report.Appendf(TEXT("  Prefab '%s' is not loaded: its loaded side is empty\n"), *ClassPath.ToString());
		}

		Entry = MoveTemp(Prefab);
		return Entry.Get();
	}

	/** Writes one level of a prefab chain on both sides: once when both describe it the same, a read and a loaded block otherwise. */
	static void LogChainLink(int32 Level, const FSoftObjectPath& Path, const TCHAR* Role, const FEntityMetaDataStore& Read, const FEntityMetaDataStore& Loaded, bool bDiffers, FStringBuilderBase& Report)
	{
		const FEntityMetaDataId ReadId = Read.FindEntity(Path);
		const FEntityMetaDataId LoadedId = Loaded.FindEntity(Path);
		const TArray<FString> ReadLines = ReadId.IsSet() ? DescribeEntity(Read, ReadId) : TArray<FString>();
		const TArray<FString> LoadedLines = LoadedId.IsSet() ? DescribeEntity(Loaded, LoadedId) : TArray<FString>();
		const bool bSame = ReadId.IsSet() && LoadedId.IsSet() && ReadLines == LoadedLines;

		Report.Appendf(TEXT("    [%d] %s (%s)%s\n"), Level, *Path.ToString(), Role, bDiffers || !bSame ? TEXT(" (differs)") : TEXT(""));
		if (bSame)
		{
			for (const FString& Line : ReadLines)
			{
				Report.Appendf(TEXT("        %s\n"), *Line);
			}
			return;
		}

		if (!ReadId.IsSet())
		{
			Report.Append(TEXT("        read:   absent\n"));
		}
		for (const FString& Line : ReadLines)
		{
			Report.Appendf(TEXT("        read:   %s\n"), *Line);
		}
		if (!LoadedId.IsSet())
		{
			Report.Append(TEXT("        loaded: absent\n"));
		}
		for (const FString& Line : LoadedLines)
		{
			Report.Appendf(TEXT("        loaded: %s\n"), *Line);
		}
	}

	/**
	 * Writes the entity, then its counterpart template entity in the prefab of the innermost prefab instance around it, then that template
	 * entity's counterpart in the parent prefab, and so on. At each step the owner is the nearest entity whose class is a prefab, the current
	 * one or one of its ancestors in the tree (the placed instance, or a nested prefab instance in a template tree); the counterpart has the
	 * same path relative to that prefab's class default object. A class default object builds on the template entities of its parent class.
	 * The chain ends at a class that is not a prefab, or at a prefab that has no counterpart for the entity (the previous, nearer level added
	 * it).
	 *
	 * Known limit: for an entity inside a nested prefab instance, loading's direct archetype is in the outermost instance's prefab
	 * (Compose::Private::FPrefabInheritanceChain::LevelPaths), which this walk skips: the chain shows the innermost prefab's levels only.
	 */
	static void LogPrefabChain(const FEntityMetaDataStore& Read, const FEntityMetaDataStore& Loaded, const FSoftObjectPath& EntityPath, bool bEntityDiffers, FPrefabChainContext& Prefabs, FStringBuilderBase& Report)
	{
		Report.Appendf(TEXT("  Prefab chain of %s, entity first:\n"), *EntityPath.ToString());
		LogChainLink(0, EntityPath, TEXT("the entity"), Read, Loaded, bEntityDiffers, Report);

		constexpr int32 MaxLevels = 32;
		const FEntityMetaDataStore* Store = Read.FindEntity(EntityPath).IsSet() ? &Read : &Loaded;
		FSoftObjectPath Path = EntityPath;
		for (int32 Level = 1; Level <= MaxLevels; ++Level)
		{
			const FPrefabMetaData* Prefab = nullptr;
			FSoftObjectPath OwnerPath;
			FString EndReason = TEXT("not part of a prefab instance");
			for (FEntityMetaDataId Candidate = Store->FindEntity(Path); Candidate.IsSet(); Candidate = Store->GetParent(Candidate))
			{
				const FPrefabMetaData* ClassPrefab = Prefabs.Find(Store->GetClassPath(Candidate));
				if (!ClassPrefab)
				{
					continue;
				}

				OwnerPath = Store->GetEntityPath(Candidate);
				if (ClassPrefab->ClassDefaultPath == OwnerPath)
				{
					// A class default object's templates build on its parent class
					Prefab = Prefabs.Find(ClassPrefab->ParentClassPath);
					EndReason = FString::Printf(TEXT("%s derives from %s, not a prefab"), *ClassPrefab->ClassPath.ToString(), *ClassPrefab->ParentClassPath.ToString());
				}
				else
				{
					Prefab = ClassPrefab;
				}
				break;
			}
			if (!Prefab)
			{
				Report.Appendf(TEXT("    end of chain: %s\n"), *EndReason);
				return;
			}

			// Same path relative to the prefab's class default object: its subobjects start with ':', deeper levels with '.'
			FString Relative = Path.ToString().RightChop(OwnerPath.ToString().Len());
			Relative.RemoveFromStart(TEXT("."));
			Relative.RemoveFromStart(TEXT(":"));
			const FString Delimiter = Prefab->ClassDefaultPath.GetSubPathString().IsEmpty() ? TEXT(":") : TEXT(".");
			Path = FSoftObjectPath(Relative.IsEmpty() ? Prefab->ClassDefaultPath.ToString() : Prefab->ClassDefaultPath.ToString() + Delimiter + Relative);

			const FString Role = FString::Printf(TEXT("template in %s"), *Prefab->ClassPath.ToString());
			LogChainLink(Level, Path, *Role, Prefab->Read, Prefab->Loaded, /*bDiffers*/ false, Report);

			const bool bInRead = Prefab->Read.FindEntity(Path).IsSet();
			if (!bInRead && !Prefab->Loaded.FindEntity(Path).IsSet())
			{
				Report.Appendf(TEXT("    end of chain: absent from %s, the previous level added it\n"), *Prefab->ClassPath.ToString());
				return;
			}
			Store = bInRead ? &Prefab->Read : &Prefab->Loaded;
		}
	}

	/** Compares one map or prefab package and appends its results to the report. Returns false when it could not be verified or differs. */
	static bool VerifyPackage(const FString& Map, const FVerifyOptions& Options, FStringBuilderBase& Report)
	{
		FName PackageName;
		FString Filename;
		if (!ResolveMap(Map, PackageName, Filename))
		{
			UE_LOGF(LogEntityMetaData, Error, "Unknown map or prefab '%ls'", *Map);
			Report.Appendf(TEXT("'%s': unknown map or prefab\n"), *Map);
			return false;
		}

		// A map file is a world; any other package is read as a prefab, rooted at its class default object
		const bool bPrefab = !Filename.EndsWith(FPackageName::GetMapPackageExtension());

		FEntityMetaDataStore ReadStore;
		FEntityMetaDataStore LoadedStore;
		FStoreReferences References(ReadStore, LoadedStore);

		// 1. From the package headers, before anything of the map is in memory. References are loaded so both sides compare
		// objects, not a path against an object; class chains are resolved like the editor world's metadata does
		FScanOptions ReadOptions;
		ReadOptions.ClassProvider = UEntityClassMetaData::Get();
		ReadOptions.bLoadReferencedObjects = true;
		ReadOptions.bRootAtClassDefaultObjects = bPrefab;
		if (!ScanPackageMetaData(Filename, PackageName, ReadOptions, ReadStore))
		{
			UE_LOGF(LogEntityMetaData, Error, "Could not read the entity metadata of '%ls' from '%ls'", *PackageName.ToString(), *Filename);
			Report.Appendf(TEXT("'%s': could not read its entity metadata from '%s'\n"), *PackageName.ToString(), *Filename);
			return false;
		}

		// 2. From the loaded package
		FLoadedPackage Loaded;
		if (!LoadEntityPackage(PackageName, Options.bInitWorld, Loaded) || (!bPrefab && !Loaded.World))
		{
			UE_LOGF(LogEntityMetaData, Error, "Could not load '%ls'", *PackageName.ToString());
			Report.Appendf(TEXT("'%s': could not load it\n"), *PackageName.ToString());
			if (Loaded.Package)
			{
				UnloadEntityPackage(Loaded);
			}
			return false;
		}
		// The full package path: maps of the same name in different folders keep their own files
		const FString TempDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EntityMetaData") / TEXT("Verify") / PackageName.ToString().RightChop(1));
		IFileManager::Get().DeleteDirectory(*TempDirectory, /*RequireExists*/ false, /*Tree*/ true);
		const bool bLoadedSideComplete = ReadSavedLoadedPackage(Loaded, TempDirectory, ReadOptions, LoadedStore);

		// 3. Compare and report
		TArray<FEntityMetaDataDiff> Diffs;
		CompareStores(ReadStore, LoadedStore, Options.Compare, Diffs);

		if (!bLoadedSideComplete)
		{
			UE_LOGF(LogEntityMetaData, Error, "'%ls': some packages of the loaded %ls failed to save or read back", *PackageName.ToString(), bPrefab ? TEXT("prefab") : TEXT("map"));
			Report.Appendf(TEXT("'%s': some packages of the loaded %s failed to save or read back, see the errors above\n"), *PackageName.ToString(), bPrefab ? TEXT("prefab") : TEXT("map"));
		}

		if (Diffs.IsEmpty() && bLoadedSideComplete)
		{
			Report.Appendf(TEXT("'%s' matches: %d entities, %d metadata structs\n"), *PackageName.ToString(), LoadedStore.Num(), LoadedStore.NumMetadataStructs());
		}
		else if (!Diffs.IsEmpty())
		{
			Report.Appendf(TEXT("'%s' differs: %d differences (read %d entities and %d metadata structs, loaded %d and %d)\n"),
				*PackageName.ToString(), Diffs.Num(), ReadStore.Num(), ReadStore.NumMetadataStructs(), LoadedStore.Num(), LoadedStore.NumMetadataStructs());
			for (const FEntityMetaDataDiff& Diff : Diffs)
			{
				Report.Appendf(TEXT("  %s %s: %s\n"), LexToString(Diff.Kind), *Diff.EntityPath.ToString(), *Diff.Detail);
			}
		}

		// Prefab chains, to see where a difference comes from: of every entity that differs, and with -DumpPrefabChains of every
		// entity whose path contains the filter
		TSet<FSoftObjectPath> PathsWithDiffs;
		for (const FEntityMetaDataDiff& Diff : Diffs)
		{
			PathsWithDiffs.Add(Diff.EntityPath);
		}
		TSet<FSoftObjectPath> ChainEntities = PathsWithDiffs;
		if (Options.bDumpPrefabChains)
		{
			auto AddEntities = [&Options, &ChainEntities](const FEntityMetaDataStore& Store)
			{
				Store.ForEachEntity([&Options, &ChainEntities, &Store](FEntityMetaDataId Id)
				{
					const FSoftObjectPath& Path = Store.GetEntityPath(Id);
					if (Options.PrefabChainFilter.IsEmpty() || Path.ToString().Contains(Options.PrefabChainFilter))
					{
						ChainEntities.Add(Path);
					}
				});
			};
			AddEntities(ReadStore);
			AddEntities(LoadedStore);
		}
		TArray<FSoftObjectPath> SortedChainEntities = ChainEntities.Array();
		SortedChainEntities.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B)
		{
			return A.ToString().Compare(B.ToString(), ESearchCase::CaseSensitive) < 0;
		});
		FPrefabChainContext Prefabs(TempDirectory, ReadOptions, Report);
		References.SetPrefabs(&Prefabs);
		for (const FSoftObjectPath& EntityPath : SortedChainEntities)
		{
			LogPrefabChain(ReadStore, LoadedStore, EntityPath, PathsWithDiffs.Contains(EntityPath), Prefabs, Report);
		}

		// The stores reference objects of the map: empty them before the map goes
		References.SetPrefabs(nullptr);
		Prefabs.Reset();
		ReadStore.Reset();
		LoadedStore.Reset();
		UnloadEntityPackage(Loaded);
		if (!Options.bKeepSaved)
		{
			IFileManager::Get().DeleteDirectory(*TempDirectory, /*RequireExists*/ false, /*Tree*/ true);
		}
		return bLoadedSideComplete && Diffs.IsEmpty();
	}
}

UEntityMetaDataVerifyCommandlet::UEntityMetaDataVerifyCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UEntityMetaDataVerifyCommandlet::Main(const FString& Params)
{
	using namespace UE::EntityMetaData;

	// The two-list overload keeps -Key=Value in the switches, where ApplyCommandLineSwitches finds it
	TArray<FString> Tokens;
	TArray<FString> Switches;
	ParseCommandLine(*Params, Tokens, Switches);
	if (!ApplyCommandLineSwitches(this, Switches))
	{
		return 1;
	}

	TArray<FString> MapsToVerify;
	if (!Private::ParseMaps(Maps, MapList, MapsToVerify) || MapsToVerify.IsEmpty())
	{
		UE_LOGF(LogEntityMetaData, Error, "Usage: -run=EntityMetaDataVerify -Maps=<Map>[+<Map>...] [-MapList=<File>] [-NoInitWorld] [-KeepSaved] [-DumpPrefabChains] [-PrefabChainFilter=<Text>] [-Tolerance=<Value>]");
		return 1;
	}

	Private::FVerifyOptions Options;
	Options.bInitWorld = !bNoInitWorld;
	Options.bKeepSaved = bKeepSaved;
	Options.bDumpPrefabChains = bDumpPrefabChains || !PrefabChainFilter.IsEmpty();
	Options.PrefabChainFilter = PrefabChainFilter;
	Options.Compare.Tolerance = Tolerance;

	// Loading and saving log plenty of their own: the results are collected and logged in one block at the end
	TStringBuilder<16384> Report;
	int32 NumFailed = 0;
	for (const FString& Map : MapsToVerify)
	{
		if (!Private::VerifyPackage(Map, Options, Report))
		{
			++NumFailed;
		}
	}
	Report.Appendf(TEXT("Entity metadata verification: %d of %d maps match"), MapsToVerify.Num() - NumFailed, MapsToVerify.Num());

	if (NumFailed == 0)
	{
		UE_LOGF(LogEntityMetaData, Display, "Entity metadata verification results:\n%ls", Report.ToString());
	}
	else
	{
		UE_LOGF(LogEntityMetaData, Warning, "Entity metadata verification results:\n%ls", Report.ToString());
	}
	return NumFailed == 0 ? 0 : 1;
}
