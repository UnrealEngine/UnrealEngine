// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "NavigationEditorSubsystem.generated.h"

class ANavMeshBoundsVolume;
class ARecastNavMesh;
class UAsyncFunctionResultNavigationBuild;
class UNavigationSystemV1;
class UWorld;

namespace UE::NavigationEditor
{
/**
 * The ExtraArgs BuildWorldPartitionNavigation and CleanWorldPartitionNavigation run the World Partition navigation builder with:
 * Build Paths' rendering and source-control switches, with the provider quoted and without its -log and -Verbose, and -CleanPackages for
 * the clean, which deletes the navigation data packages. Exported so the navigation tests can check the command line.
 * @param SourceControlProviderName the provider the child process checks packages out with
 * @param bCleanPackages whether the child deletes the packages instead of building them
 * @return the builder's command line switches
 */
NAVIGATIONSYSTEMEDITOR_API FString MakeWorldPartitionNavigationBuilderArgs(const FString& SourceControlProviderName, bool bCleanPackages);
} // namespace UE::NavigationEditor

/**
 * Script access to navigation builds: readiness queries over a world's navmesh tiles, the build steps the editor's Build Paths menu runs,
 * and the World Partition navigation build the editor runs as a child process over the saved map.
 * Every function names the world it works on, through the world itself or the actor it acts on; a Play In Editor world is accepted
 * where the function's doc does not restrict it to the editor world.
 * Where a function here differs from its Build menu action on purpose, the function's doc says so.
 */
UCLASS(MinimalAPI)
class UNavigationEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/**
	 * Whether every navmesh tile whose 2D footprint overlaps the disc of Radius around Location holds built data.
	 * Height is ignored.
	 * A built tile with no geometry counts only when the navmesh stores empty tile layers, so an unbuilt region and an empty one read the same;
	 * data that is stale after an edit still reads as ready, and a disc reaching past the navmesh's int32 tile grid reads as not ready.
	 * Raises a script error for a null or destroyed World, a non-finite Location, a Radius that is not finite and positive,
	 * a disc covering more tiles than the navmesh allows in one rectangle, an unsupported AgentName,
	 * an agent without registered navmesh data, or a world without a navigation system.
	 * @param World the world whose navigation is queried
	 * @param Location world-space center of the disc; finite
	 * @param Radius disc radius in world units; finite and greater than zero
	 * @param AgentName a supported agent's name, or None for the default agent
	 * @return true when every overlapped tile is built; false otherwise, and after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API bool IsNavigationDataReadyInRadius(UWorld* World, const FVector& Location, double Radius
		, FName AgentName = NAME_None);

	/**
	 * Same test for every tile within Radius of the Start to End segment, in 2D; same raises, with Start and End in place of Location.
	 * @param World the world whose navigation is queried
	 * @param Start world-space start of the segment; finite
	 * @param End world-space end of the segment; finite
	 * @param Radius distance from the segment in world units; finite and greater than zero
	 * @param AgentName a supported agent's name, or None for the default agent
	 * @return true when every tile within Radius of the segment is built; false otherwise, and after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API bool IsNavigationDataReadyAlongSegment(UWorld* World, const FVector& Start, const FVector& End
		, double Radius, FName AgentName = NAME_None);

	/**
	 * Rebuilds World's navigation data with the navigation system's Build(), which Build Paths and the RebuildNavigation console command run.
	 * Blocks until generation has finished, and returns a result that is already complete; a navigation system subclass's Build() override runs.
	 * Data a full rebuild skips (a game world without runtime generation, build bounds set) is reported with bRebuilt false.
	 * Fails, without building, when World is null, destroyed or being cleaned up, has no navigation system, the system is static,
	 * the build is locked, there is nowhere to build, or the call comes from inside another BuildNavigation's build;
	 * fails after the build when a listener inside it destroyed the world or replaced its navigation system.
	 * A refusal Build() makes on its own after these checks (a lock a subclass's override sets) is only logged, and the call reports success.
	 * Not undoable. The chunked build of a partitioned world is BuildWorldPartitionNavigation.
	 * @param World the world to build
	 * @return the completed result, with Error set for the failures
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API UAsyncFunctionResultNavigationBuild* BuildNavigation(UWorld* World);

	/**
	 * Re-registers Volume's current bounds and supported agents with its world's navigation system, as finishing a viewport move does.
	 * Needed after SetActorLocation, SetActorScale3D, SetActorTransform or a root component property write, which notify no one.
	 * The update is queued and applied on the navigation system's next tick (not while the world is paused, unless its navigation
	 * system ticks while paused, nor for the editor world during PIE), so bounds read or tiles queried right after the call still
	 * reflect the old registration.
	 * Raises a script error when Volume is null, destroyed or not in a world, when its world has no navigation system,
	 * or when the navigation system is static.
	 * @param Volume a bounds volume placed in a world
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void UpdateNavigationBounds(ANavMeshBoundsVolume* Volume);

	/**
	 * Destroys an editor world's navigation system and creates it again from the project settings and the world's NavSystemConfigOverride,
	 * what NavSystemConfigOverride.ApplyChanges does without needing an override actor.
	 * The new system takes the class defaults of the configured navigation system class, so a property written on that class default object
	 * (Supported Agents, Generate Navigation Only Around Navigation Invokers) reaches the level through this call;
	 * baking volumes then narrow a build only for navmeshes with runtime generation.
	 * Navigation data of agents no longer supported is unregistered and destroyed when the map is next opened;
	 * with nowhere to build (no NavMeshBoundsVolume and the world not whole-world navigable) every navigation data is destroyed on the call.
	 * Not undoable. Does not build; call BuildNavigation after.
	 * Raises a script error when World is null, destroyed or being cleaned up, is not an editor world, is not initialized,
	 * or has no world settings.
	 * @param World the editor world whose navigation system is recreated
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void RecreateNavigationSystem(UWorld* World);

	/**
	 * Exports each navigation data of World through its generator (a Recast navmesh writes its input geometry and generator settings as .obj)
	 * and returns the written paths; the ExportNavigation console command writes the same files and resolves Directory the same way.
	 * Files are named <Directory>/<WorldName>_NavDataSet<N>_<rest>, N being the navigation data's index in the navigation data set and the rest
	 * the generator's; navigation data without a generator (a static navmesh in a game world), a navmesh whose generator has no valid
	 * navigation bounds and data whose generator exports nothing write no file, so N can have gaps and the list can be shorter than the set,
	 * or empty. Directory is created when missing.
	 * Raises a script error when World is null or destroyed, has no navigation system or no navigation octree, no navigation data has a
	 * generator, Directory cannot be created, a file could not be written (the raise lists the files that were),
	 * or the export is compiled out (it needs ENABLE_VISUAL_LOG and neither UE_BUILD_SHIPPING nor UE_BUILD_TEST).
	 * @param World the world whose navigation data is exported
	 * @param Directory where the files go, absolute or relative to the project directory; the project's Saved directory when empty
	 * @return the written files as absolute paths; empty after a raise or when no navigation data wrote a file
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API TArray<FString> ExportNavigationData(UWorld* World, const FString& Directory = TEXT(""));

	/**
	 * Builds the navigation data chunks of a partitioned world in an external process, the build Build Paths runs for a partitioned world
	 * with ai.nav.bNavmeshAllowPartitionedBuildingFromEditor on; with it off the menu runs the in-process build instead,
	 * the one BuildNavigation runs, and this call raises.
	 * Blocks until the build ends. The world is unloaded and reopened, so references to it, its actors and its world subsystems become invalid,
	 * and once the world is unloaded every open asset editor is closed. Not undoable.
	 * Every modified package, map or content, must be saved first;
	 * BuildNavigation dirties the navigation data, so the call is refused after it until that is saved.
	 * The world must be the partitioned world open in the editor, outside Play In Editor, and not being or having been cleaned up.
	 * The chunk grid and the builder's loading cell size are the world settings NavigationDataChunkGridSize and NavigationDataBuilderLoadingCellSize.
	 * Raises a script error when refused, canceled, when the builder process exits with an error, as it does when it cannot load or run the map,
	 * or when the built map cannot be reopened afterwards (the build's changes are on disk, the editor is left on a blank map);
	 * a package the builder could not delete, save, add or submit is logged by the builder but does not fail the call, as in the menu build,
	 * until the builder reports those failures itself, and a builder process that fails to start is not detected and reports success.
	 * A raise for a process that exited with an error carries the builder's log path and the builder's own error lines
	 * (the first twenty, the rest counted), which the editor log also holds under LogWorldPartitionEditor.
	 * The build dialog's Verbose option is not offered: it only raises LogWorldPartitionBuilderCommandlet, which writes no verbose lines.
	 * @param World the partitioned editor world open in the editor
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void BuildWorldPartitionNavigation(UWorld* World);

	/**
	 * Deletes every NavigationDataChunkActor package of a partitioned world in an external process, the World Partition navigation builder
	 * run with -CleanPackages. Same requirements, blocking, world reload and raises as BuildWorldPartitionNavigation. Not undoable.
	 * @param World the partitioned editor world open in the editor
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void CleanWorldPartitionNavigation(UWorld* World);

	/** Hides the tools that write or delete files outside the open world from a restricted provider: export and the World Partition builder runs. */
	NAVIGATIONSYSTEMEDITOR_API virtual TArray<FName> GetToolsToHide_Implementation(
		const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;

private:
	/** What RunWorldPartitionNavigationBuilder runs the World Partition navigation builder for. */
	enum class EWorldPartitionNavigationOperation : uint8
	{
		Build,
		/** The builder run with -CleanPackages. */
		Clean,
	};

	/** BuildWorldPartitionNavigation and CleanWorldPartitionNavigation: checks the shared preconditions and runs the builder for Operation. */
	static void RunWorldPartitionNavigationBuilder(UWorld* World, EWorldPartitionNavigationOperation Operation);

	/** World's navigation system; null after raising a script error when World is null or destroyed or has none. */
	static UNavigationSystemV1* GetNavigationSystemOrRaise(UWorld* World);

	/**
	 * The navmesh a readiness query over QueryBox runs against.
	 * Null after raising a script error when the world is null or destroyed or has no navigation system, for a non-finite or non-positive radius,
	 * a non-finite or oversized box, an unknown agent, no registered data or data that is not a navmesh,
	 * a navmesh without a tile size, or navmesh support compiled out.
	 */
	static ARecastNavMesh* GetNavMeshForReadinessQueryOrRaise(UWorld* World, const FBox& QueryBox, double Radius, FName AgentName);
};
