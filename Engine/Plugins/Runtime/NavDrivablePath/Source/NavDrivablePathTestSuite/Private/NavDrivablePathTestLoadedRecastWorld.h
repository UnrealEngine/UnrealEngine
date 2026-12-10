// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class ANavDrivablePathTestingActor;
class ARecastNavMesh;
class UNavigationSystemV1;
class UPackage;
class UWorld;
struct FSoftObjectPath;

namespace UE::NavDrivablePath::Test
{
	/**
	 * Loads an authored map as the editor's current map, with the navmesh saved in it. The editor owns all three: they are valid
	 * from a successful Load until the next map load, which destroys the world. Game thread only.
	 */
	struct FLoadedRecastWorld
	{
		UWorld* World = nullptr;
		UNavigationSystemV1* NavSys = nullptr;
		ARecastNavMesh* NavMesh = nullptr;

		/**
		 * Loads Map and finds its default navmesh. False, with an error on Test naming the map, when the editor has unsaved changes to a saved
		 * map, or when the map does not load, has no Recast navmesh, rebuilds its navmesh on load, or has no tiles. An unsaved untitled map
		 * is discarded, with an info line on Test naming its packages.
		 */
		bool Load(FAutomationTestBase& Test, const FSoftObjectPath& Map);

		/**
		 * Collects, after a successful Load, the testing actors of every loaded level that search a pair: bSearchStart set and an OtherActor
		 * to search to. Adds an error to Test for a pair in which neither actor searches, a pair searched from a plain
		 * ANavigationTestingActor, a search start without an OtherActor, and a map with no pair to search. The level owns the actors: they
		 * are valid until the next map load.
		 */
		void CollectPairedSearchStarts(FAutomationTestBase& Test, TArray<ANavDrivablePathTestingActor*>& OutSearchStarts) const;
	};

	/**
	 * Returns the short name of the map at Index as a complex test's entry name, with the index appended to every entry's name when two
	 * maps in the list share a short name: the automation controller merges entries whose names match. The index is then the text after
	 * the last underscore of each name, so no two names can match, whatever the maps are called.
	 */
	FString GetMapEntryName(TConstArrayView<FSoftObjectPath> Maps, int32 Index);

	/**
	 * Collects the dirty packages a change of the editor's map would discard: the editor world's levels, their build data and their
	 * external actors, and the dirty or new worlds that do not survive a map change, plus the map LoadingPackageName names when set, which
	 * cannot survive its own load. Saved maps go to OutSavedPackages, untitled ones under /Temp to OutUntitledPackages.
	 */
	void CollectPackagesLostOnMapChange(const FString& LoadingPackageName, TArray<UPackage*>& OutSavedPackages
		, TArray<UPackage*>& OutUntitledPackages);

	/**
	 * Collects the dirty packages a new map discards: the editor world's levels, their build data and their external actors. NewMap keeps
	 * every other loaded world, so none of them blocks. Saved maps go to OutSavedPackages, untitled ones under /Temp to OutUntitledPackages.
	 */
	void CollectPackagesLostOnNewMap(TArray<UPackage*>& OutSavedPackages, TArray<UPackage*>& OutUntitledPackages);

	/** Returns the packages' names, comma separated. */
	FString JoinPackageNames(const TArray<UPackage*>& Packages);
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
