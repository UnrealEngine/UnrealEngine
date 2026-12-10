// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestLoadedRecastWorld.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "NavDrivablePathTestingActor.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/**
		 * Sorts the worlds outside the editor world's levels as UEditorEngine::Map_Load treats the map LoadingPackageName names. A world of
		 * that map is reused when it was never initialized, so its unsaved edits would be tested, and refused on a dialog when it was and is
		 * dirty or new: its package goes to OutBlockingPackages when dirty, or new and initialized, with its dirty build data and external
		 * actor packages, whose edits the reload loses. Any other new world stays loaded through the map change, so the packages of the
		 * world, its build data and its external actors go to OutSurvivingPackages: their edits are not lost. Every other world is unloaded,
		 * and UPackageTools::UnloadPackages stops on a dialog for a dirty one, so a dirty saved world's package goes to OutBlockingPackages,
		 * with its dirty build data and external actor packages, whose edits the unload loses. A redirector is not followed: Load refuses
		 * one loaded in memory, and PackageIsAMapFile one on disk, whose package lost its map flag with its world (UWorld::Rename).
		 */
		void SortWorldPackagesOutsideEditorWorld(const UWorld* const EditorWorld, const FString& LoadingPackageName
			, TSet<UPackage*>& OutSurvivingPackages, TArray<UPackage*>& OutBlockingPackages)
		{
			for (TObjectIterator<UWorld> WorldIt; WorldIt; ++WorldIt)
			{
				const UWorld* const World = *WorldIt;
				if (!IsValid(World) || World->PersistentLevel == nullptr
					|| (EditorWorld != nullptr && EditorWorld->GetLevels().Contains(World->PersistentLevel)))
				{
					continue;
				}

				UPackage* const WorldPackage = World->GetPackage();
				const bool bIsNew = WorldPackage->HasAnyPackageFlags(PKG_NewlyCreated);
				const auto AddIfDirty = [&OutBlockingPackages](UPackage* const Package)
				{
					if (Package->IsDirty())
					{
						OutBlockingPackages.AddUnique(Package);
					}
				};

				const auto AddDirtyDependentPackages = [&AddIfDirty, World]()
				{
					if (World->PersistentLevel->MapBuildData != nullptr)
					{
						AddIfDirty(World->PersistentLevel->MapBuildData->GetPackage());
					}

					for (UPackage* const ExternalPackage : World->PersistentLevel->GetLoadedExternalObjectPackages())
					{
						AddIfDirty(ExternalPackage);
					}
				};

				if (WorldPackage->GetName() == LoadingPackageName)
				{
					if (bIsNew && World->HasEverBeenInitialized())
					{
						OutBlockingPackages.AddUnique(WorldPackage);
					}

					AddIfDirty(WorldPackage);
					AddDirtyDependentPackages();
				}
				else if (bIsNew)
				{
					OutSurvivingPackages.Add(WorldPackage);
					if (World->PersistentLevel->MapBuildData != nullptr)
					{
						OutSurvivingPackages.Add(World->PersistentLevel->MapBuildData->GetPackage());
					}

					for (UPackage* const ExternalPackage : World->PersistentLevel->GetLoadedExternalObjectPackages())
					{
						OutSurvivingPackages.Add(ExternalPackage);
					}
				}
				else if (WorldPackage != GetTransientPackage())
				{
					AddIfDirty(WorldPackage);
					AddDirtyDependentPackages();
				}
			}
		}

		/** Adds a dirty package to the untitled list when it lives under /Temp, else to the saved list; a package already in its list stays once. */
		void AddDirtyPackage(UPackage* const Package, TArray<UPackage*>& InOutSavedPackages, TArray<UPackage*>& InOutUntitledPackages)
		{
			TArray<UPackage*>& Packages = FPackageName::IsTempPackage(Package->GetName()) ? InOutUntitledPackages : InOutSavedPackages;
			Packages.AddUnique(Package);
		}

		/**
		 * Collects the dirty packages of the world's levels, their build data and their external actors. GetDirtyWorldPackages leaves out
		 * a world outside the asset tools' writable folders, and LoadMap loses its edits all the same.
		 */
		void CollectDirtyLevelPackages(const UWorld* const World, TArray<UPackage*>& InOutSavedPackages, TArray<UPackage*>& InOutUntitledPackages)
		{
			if (World == nullptr)
			{
				return;
			}

			const auto AddIfDirty = [&InOutSavedPackages, &InOutUntitledPackages](UPackage* const Package)
			{
				// A new actor package that is empty again holds nothing to lose; GetDirtyWorldPackages skips those too.
				const bool bIsEmptyNewPackage = Package->HasAnyPackageFlags(PKG_NewlyCreated) && UPackage::IsEmptyPackage(Package);
				if (Package->IsDirty() && !bIsEmptyNewPackage)
				{
					AddDirtyPackage(Package, InOutSavedPackages, InOutUntitledPackages);
				}
			};

			for (const ULevel* const Level : World->GetLevels())
			{
				if (Level == nullptr)
				{
					continue;
				}

				AddIfDirty(Level->GetPackage());
				if (Level->MapBuildData != nullptr)
				{
					AddIfDirty(Level->MapBuildData->GetPackage());
				}

				for (UPackage* const ExternalPackage : Level->GetLoadedExternalObjectPackages())
				{
					AddIfDirty(ExternalPackage);
				}
			}
		}
	}

	FString JoinPackageNames(const TArray<UPackage*>& Packages)
	{
		TArray<FString> Names;
		for (const UPackage* const Package : Packages)
		{
			Names.Add(Package->GetName());
		}

		return FString::Join(Names, TEXT(", "));
	}

	void CollectPackagesLostOnNewMap(TArray<UPackage*>& OutSavedPackages, TArray<UPackage*>& OutUntitledPackages)
	{
		const UWorld* const CurrentWorld = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
		CollectDirtyLevelPackages(CurrentWorld, OutSavedPackages, OutUntitledPackages);
	}

	void CollectPackagesLostOnMapChange(const FString& LoadingPackageName, TArray<UPackage*>& OutSavedPackages
		, TArray<UPackage*>& OutUntitledPackages)
	{
		const UWorld* const CurrentWorld = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
		TSet<UPackage*> SurvivingPackages;
		TArray<UPackage*> BlockingPackages;
		SortWorldPackagesOutsideEditorWorld(CurrentWorld, LoadingPackageName, SurvivingPackages, BlockingPackages);
		FEditorFileUtils::GetDirtyWorldPackages(OutSavedPackages
			, [&SurvivingPackages, &OutSavedPackages, &OutUntitledPackages](UPackage* const Package)
		{
			if (!SurvivingPackages.Contains(Package))
			{
				AddDirtyPackage(Package, OutSavedPackages, OutUntitledPackages);
			}

			return true;
		});
		CollectDirtyLevelPackages(CurrentWorld, OutSavedPackages, OutUntitledPackages);
		// Added whether or not GetDirtyWorldPackages listed them, since it skips the folders the asset tools cannot write to and a new world
		// with no edits yet, and as saved whatever their folder: a load stops on a dialog for them or tests their unsaved edits, while an
		// untitled map of the editor world is only lost.
		for (UPackage* const Package : BlockingPackages)
		{
			OutSavedPackages.AddUnique(Package);
		}
	}

	FString GetMapEntryName(const TConstArrayView<FSoftObjectPath> Maps, const int32 Index)
	{
		bool bShortNamesShared = false;
		TSet<FString> ShortNames;
		for (const FSoftObjectPath& Map : Maps)
		{
			bool bIsAlreadyInSet = false;
			ShortNames.Add(FPackageName::GetShortName(Map.GetLongPackageName()), &bIsAlreadyInSet);
			bShortNamesShared |= bIsAlreadyInSet;
		}

		const FString ShortName = FPackageName::GetShortName(Maps[Index].GetLongPackageName());
		return bShortNamesShared ? FString::Printf(TEXT("%s_%d"), *ShortName, Index) : ShortName;
	}

	bool FLoadedRecastWorld::Load(FAutomationTestBase& Test, const FSoftObjectPath& Map)
	{
		World = nullptr;
		NavSys = nullptr;
		NavMesh = nullptr;
		// LoadMap asks on a dialog whether to end a Play In Editor session, which an unattended run cannot answer.
		if (GEditor != nullptr && GEditor->PlayWorld != nullptr)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' was not loaded: a Play In Editor session is running; stop it first"), *Map.ToString()));
			return false;
		}

		const FString PackageName = Map.GetLongPackageName();
		FString MapFilePath;
		if (!FEditorFileUtils::IsMapPackageAsset(PackageName, MapFilePath))
		{
			// LoadMap would stop an interactive run on a dialog for a name outside the mounted content or for a package that is not a map.
			// A package flagged as holding map data without being a map passes and would still reach that dialog.
			Test.AddError(FString::Printf(TEXT("Map '%s' does not exist or is not a map"), *Map.ToString()));
			return false;
		}

		// PackageIsAMapFile passes a file it cannot open, which Map_Load then fails on with a dialog.
		if (!TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*MapFilePath)).IsValid())
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' was not loaded: its file '%s' cannot be read"), *Map.ToString(), *MapFilePath));
			return false;
		}

		// Map_Load stops an interactive run on a dialog for a file without map data or saved by an engine this one cannot read, after the
		// same check; it runs here first.
		FText NotMapReason;
		if (GEditor == nullptr || !GEditor->PackageIsAMapFile(*MapFilePath, NotMapReason))
		{
			const FString Reason = GEditor != nullptr ? NotMapReason.ToString() : FString(TEXT("no editor"));
			Test.AddError(FString::Printf(TEXT("Map '%s' was not loaded: %s"), *Map.ToString(), *Reason));
			return false;
		}

		// LoadMap follows a world redirector loaded in memory, as a map renamed and not yet saved leaves behind, and asks on a dialog when
		// the destination world is initialized with unsaved changes (ShouldAbortBecauseOfUnsavedWorldToLoad). The settings name maps by
		// their own path.
		if (UPackage* const LoadedPackage = FindPackage(nullptr, *PackageName))
		{
			if (UWorld::FindWorldInPackage(LoadedPackage) == nullptr && UWorld::FollowWorldRedirectorInPackage(LoadedPackage) != nullptr)
			{
				Test.AddError(FString::Printf(TEXT("Map '%s' is a redirector; name the map by its own path"), *Map.ToString()));
				return false;
			}
		}

		// LoadMap destroys the current world without a prompt, so edits made since its map was last saved would be lost. An untitled map,
		// under /Temp, is let through, since the editor-world tests leave a dirty one behind; LoadMap's own prompt skips /Temp as well, so
		// Load names the packages it discards on Test.
		TArray<UPackage*> DirtyWorldPackages;
		TArray<UPackage*> DirtyUntitledPackages;
		CollectPackagesLostOnMapChange(PackageName, DirtyWorldPackages, DirtyUntitledPackages);
		if (DirtyWorldPackages.Num() > 0)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' was not loaded: unsaved map changes in %s; save or discard them first"), *Map.ToString()
				, *JoinPackageNames(DirtyWorldPackages)));
			return false;
		}

		if (DirtyUntitledPackages.Num() > 0)
		{
			Test.AddInfo(FString::Printf(TEXT("Map '%s' replaces the unsaved untitled map: edits in %s are lost"), *Map.ToString()
				, *JoinPackageNames(DirtyUntitledPackages)));
		}

		// A vetoed load, as during a lighting build, returns false and keeps the current map; the package-name check alone would then
		// accept a map that was already open.
		constexpr bool bLoadAsTemplate = false;
		constexpr bool bShowProgress = false;
		if (!FEditorFileUtils::LoadMap(PackageName, bLoadAsTemplate, bShowProgress))
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' failed to load"), *Map.ToString()));
			return false;
		}

		// The checks above let only the named package reach LoadMap, so the editor map is that package; anything else is reported.
		UWorld* const EditorWorld = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (EditorWorld == nullptr || EditorWorld->GetOutermost()->GetName() != PackageName)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' did not load as the editor map"), *Map.ToString()));
			return false;
		}

		UNavigationSystemV1* const NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(EditorWorld);
		if (NavigationSystem == nullptr)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' has no navigation system"), *Map.ToString()));
			return false;
		}

		ARecastNavMesh* const RecastNavMesh = Cast<ARecastNavMesh>(NavigationSystem->GetDefaultNavDataInstance(FNavigationSystem::DontCreate));
		if (RecastNavMesh == nullptr)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' has no Recast navmesh"), *Map.ToString()));
			return false;
		}

		// The project's RecastNavMesh config may set bForceRebuildOnLoad; the placed actor overrides it so the saved tiles are the ones tested.
		// The bounds and the elements the load registered wait in the navigation system's queues until its next tick, where they can dirty
		// areas, and a dirty area waits there too before the generator reports it as work in progress; one tick runs all of that now.
		NavigationSystem->Tick(0.f);
		if (NavigationSystem->IsNavigationBuildInProgress() || NavigationSystem->HasDirtyAreasQueued())
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' rebuilds navmesh tiles after loading; set bForceRebuildOnLoad to false on its navmesh ")
				TEXT("actor and save it with the tiles built"), *Map.ToString()));
			return false;
		}

		if (RecastNavMesh->GetNumActiveTiles() == 0)
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' has a navmesh with no tiles; build paths and save the map"), *Map.ToString()));
			return false;
		}

		World = EditorWorld;
		NavSys = NavigationSystem;
		NavMesh = RecastNavMesh;
		return true;
	}

	void FLoadedRecastWorld::CollectPairedSearchStarts(FAutomationTestBase& Test, TArray<ANavDrivablePathTestingActor*>& OutSearchStarts) const
	{
		OutSearchStarts.Reset();
		if (World == nullptr)
		{
			Test.AddError(TEXT("No map is loaded to collect testing-actor pairs from"));
			return;
		}

		// Every loaded level, not only the active ones the iterator visits by default: a pair in a loaded sublevel is part of the map.
		constexpr EActorIteratorFlags EveryLevel = EActorIteratorFlags::SkipPendingKill;
		for (TActorIterator<ANavDrivablePathTestingActor> It(World, ANavDrivablePathTestingActor::StaticClass(), EveryLevel); It; ++It)
		{
			ANavDrivablePathTestingActor* const Start = *It;
			if (!Start->bSearchStart)
			{
				// A pair whose actors both wait to be searched from would pass unchecked. The actor with the lesser path name reports it once;
				// a partner of the base class is not visited, so its pair is reported from here.
				const ANavigationTestingActor* const Partner = Start->OtherActor;
				const bool bPartnerIsPlain = Partner != nullptr && Cast<ANavDrivablePathTestingActor>(Partner) == nullptr;
				const bool bReportsThePair = Partner != nullptr && Partner->OtherActor == Start && !Partner->bSearchStart
					&& (bPartnerIsPlain || Start->GetPathName() < Partner->GetPathName());
				if (bReportsThePair)
				{
					Test.AddError(FString::Printf(TEXT("%s and %s name each other but neither searches"), *Start->GetActorNameOrLabel()
						, *Partner->GetActorNameOrLabel()));
				}
				else if (bPartnerIsPlain && Partner->bSearchStart)
				{
					// The plain actor searches the pair and plans nothing, so the pair would pass with no arc path checked.
					Test.AddError(FString::Printf(TEXT("%s is searched from %s, an ANavigationTestingActor that plans no arc path")
						, *Start->GetActorNameOrLabel(), *Partner->GetActorNameOrLabel()));
				}

				continue;
			}

			if (Start->OtherActor == nullptr)
			{
				// The editor's first tick would pair such a start with another unpaired actor; the map has to say which.
				Test.AddError(FString::Printf(TEXT("%s searches but has no OtherActor"), *Start->GetActorNameOrLabel()));
				continue;
			}

			OutSearchStarts.Add(Start);
		}

		if (OutSearchStarts.IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("Map '%s' has no testing-actor pair with a search start and a goal")
				, *World->GetOutermost()->GetName()));
		}
	}
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
