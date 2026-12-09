// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "Scripting/NavMeshLinkInfo.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "NavigationEditorSubsystem.generated.h"

class ANavMeshBoundsVolume;
class ANavSystemConfigOverride;
class ARecastNavMesh;
class USplineComponent;
class USplineNavModifierComponent;
class UAsyncFunctionResultNavigationBuild;
class UGameViewportClient;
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
 * and the World Partition navigation build the editor runs as a child process over the saved map; and the links baked into a navmesh.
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
	 * Makes Override's NavigationSystemConfig the world's navigation config override and recreates the navigation system from it,
	 * the override's Apply Changes button.
	 * With no NavigationSystemConfig the world is recreated from its World Settings config.
	 * A config created from script must have the override as its outer (unreal.new_object(unreal.NavigationSystemModuleConfig,
	 * outer=override)); assign it with set_editor_property and notify_mode=unreal.PropertyAccessChangeNotifyMode.NEVER, since the
	 * default mode re-registers the override, which already replaces the navigation system and initializes it on the next editor tick.
	 * Not undoable. Does not build; call BuildNavigation after.
	 * Marks the override's package dirty, so the applied config is saved with the map.
	 * Raises a script error when Override is null or destroyed, when its NavigationSystemConfig is not outered to it (a config made
	 * without an outer lives in the transient package and is not saved), or for the world conditions RecreateNavigationSystem raises on.
	 * @param Override a NavSystemConfigOverride placed in an editor world
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void ApplyNavSystemConfigOverride(ANavSystemConfigOverride* Override);

	/**
	 * Recomputes the bounds of Component's spline and pushes its modifier volumes to the navigation system, the component's
	 * UpdateNavigationData button.
	 * The editor tick does this for spline shape and transform changes only when Update Nav Data On Spline Change is set.
	 * The bounds are recomputed on the call; the modifier volumes reach the navigation octree on the navigation system's next tick.
	 * In a world without a navigation system the call still recomputes the bounds and raises nothing.
	 * Raises a script error when Component is null, destroyed or not registered in a world.
	 * @param Component a spline navigation modifier on an actor in a world
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void UpdateSplineNavModifier(USplineNavModifierComponent* Component);

	/**
	 * Points Component at Spline, as picking it in the component's Nav Modifier Spline row does: the reference is built the
	 * way the picker builds it (the actor's variable name for a native or Blueprint-added spline, else the spline's name
	 * inside the actor), written in a transaction, and the component is notified. Setting the spline it already names does nothing.
	 * Null clears the reference, the picker's Clear; a cleared reference still resolves to the actor's root component when
	 * that is a spline (see GetSplineNavModifierSpline).
	 * The notification re-registers Component and reruns its actor's construction scripts: Component and Spline are replaced
	 * by new objects if a Blueprint created them, so get them from the actor again after the call.
	 * Undo restores the reference when Component is transactional, as components added in the editor are.
	 * Call UpdateSplineNavModifier afterwards to recompute the bounds and push the modifier volumes.
	 * For a component of a Blueprint or of a class default object set attached_spline.component_property to the spline's
	 * variable name instead; this function takes components of actors in an editor world only.
	 * Raises a script error when Component is null or destroyed, has no valid owning actor, is a template or outside an editor
	 * world, or is not editable in the Details panel; when Spline is destroyed, belongs to another actor, or is one the picker does
	 * not list (created by a user construction script, a visualization component, or a native component no visible property
	 * of the actor points at); and when the reference built for Spline does not resolve back to it (a native spline held
	 * only in an array or map property).
	 * @param Component a spline navigation modifier on an actor in an editor world
	 * @param Spline a spline component of the same actor, or null to clear
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void SetSplineNavModifierSpline(USplineNavModifierComponent* Component, USplineComponent* Spline = nullptr);

	/**
	 * The spline Component marks the navmesh along: what its Nav Modifier Spline reference resolves to on its actor.
	 * An empty reference resolves to the actor's root component, so this returns the root when it is a spline although the
	 * Details row shows no spline; a reference that names nothing, or a component that is not a spline, returns null.
	 * Raises a script error when Component is null or destroyed or has no valid owning actor.
	 * @param Component a spline navigation modifier on an actor, in any world
	 * @return the resolved spline, or null when the modifier has none; null after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API USplineComponent* GetSplineNavModifierSpline(USplineNavModifierComponent* Component);

	/**
	 * Whether the project's navigation system class generates navigation only around navigation invokers
	 * (Project Settings > Navigation System > Generate Navigation Only Around Navigation Invokers).
	 * Navigation baking volumes narrow a build only when it is restricted to active tiles: a navmesh with runtime generation in this mode,
	 * or a world-partitioned navmesh.
	 * Raises a script error when the project's navigation system class is not a NavigationSystemV1.
	 * @return the class default; false after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API bool IsNavigationGeneratedOnlyAroundInvokers();

	/**
	 * Sets Generate Navigation Only Around Navigation Invokers on the project's navigation system class defaults.
	 * Unlike Project Settings this call does not save the project config; a Project Settings save of the whole Navigation System
	 * section, as an array edit such as Supported Agents makes, writes it.
	 * An open world keeps its navigation system's value until RecreateNavigationSystem; a world whose navigation config sets
	 * InvokerGenerationModeOverride, or names another navigation system class, keeps its own mode after it.
	 * Raises a script error when the project's navigation system class is not a NavigationSystemV1.
	 * @param bEnabled true for invoker-only generation
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Build")
	static NAVIGATIONSYSTEMEDITOR_API void SetNavigationGeneratedOnlyAroundInvokers(bool bEnabled);

	/**
	 * Exports each navigation data of World through its generator (a Recast navmesh writes its input geometry and generator settings as .obj)
	 * and returns the written paths; the ExportNavigation console command writes the same files and resolves Directory the same way.
	 * Files are named <Directory>/<WorldName>_NavDataSet<N>_<rest>, N being the navigation data's index in the navigation data set and the rest
	 * the generator's; navigation data without a generator (a Static Recast navmesh in a game world, except one the navigation system
	 * spawned there to fill missing navigation data, which keeps the generator of its initial rebuild until the generator is next
	 * reconstructed), a navmesh whose generator has no valid navigation bounds and data whose generator exports nothing write no file,
	 * so N can have gaps and the list can be shorter than the set, or empty. Directory is created when missing.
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

	/**
	 * Writes the debug snapshot of World's default navigation data generator into the Visual Logger, on World's row under LogNavigation at Log,
	 * as the LogNavOctree console command does. A Recast generator writes the navigation octree elements inside the default navigation data's
	 * bounds, once per Recast navmesh of the system, nav areas one verbosity step lower; another generator writes what its GrabDebugSnapshot does.
	 * An octree with no geometry or modifiers inside those bounds writes an entry with no shapes.
	 * Read it back with LogVisualizerSubsystem.get_owner_name(World) and get_entries filtered to the LogNavigation category, which needs the
	 * Log Visualizer window open or its data capture on while the dump is written; an entry with no shapes is not returned by that filter.
	 * Raises a script error when World is null or destroyed, the Visual Logger is not recording, AI logging is disabled, World has no
	 * navigation system, its default navigation data is missing or has no generator (a Static Recast navmesh has none in a game world,
	 * except one the navigation system spawned there to fill missing navigation data, which keeps the generator of its initial rebuild
	 * until the generator is next reconstructed), there is no navigation octree, the Visual Logger did not take the dump (LogNavigation
	 * at Log is not recorded, or no entry could be created for the world), or the dump is compiled out (it needs
	 * UE_DEBUG_RECORDING_USING_VLOG and ENABLE_VISUAL_LOG).
	 * @param World the world whose default navigation data generator writes the debug snapshot
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API void DumpNavigationDataToVisualLogger(UWorld* World);

	/**
	 * Turns Visual Logger logging of Detour crowd agents on or off for every crowd manager in the editor process, as the ai.crowd.DebugVisLog
	 * console variable does: each active agent owned by an actor then writes its path corners, corridor and move segment under
	 * LogCrowdFollowing on that actor's row. Entries are written only while the Visual Logger records; the switch may be set before.
	 * The write has console priority, so later writes of lower priority (code, ini, hotfix) are ignored for the session, as after typing it.
	 * Raises a script error when the console variable is not registered.
	 * @param bEnabled true to log crowd agents
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API void SetCrowdVisualLoggingEnabled(bool bEnabled);

	/**
	 * Whether Detour crowd agents are logged to the Visual Logger, the ai.crowd.DebugVisLog console variable.
	 * Raises a script error when the console variable is not registered.
	 * @return the console variable's value; false after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API bool IsCrowdVisualLoggingEnabled();

	/**
	 * Shows or hides navigation in World's game viewport, as the console command show Navigation toggles it there: sets the viewport's
	 * Navigation show flag and gives the default navigation data a rendering component when it has none.
	 * In a Shipping build a call in a standalone game, showing or hiding, also disallows network travel until the process restarts,
	 * as the console command does.
	 * The flag belongs to the viewport, so it persists while the viewport does and applies to whichever world the viewport shows.
	 * The level editor viewport's Navigation show flag is the EditorAppToolset SetShowFlag tool's.
	 * Raises a script error when World is null or destroyed, is an editor world, or has no game viewport
	 * (a dedicated server, or a world not shown in a viewport); in a Shipping build also when World is not standalone or a net game is pending.
	 * @param World a Play In Editor or game world shown in a game viewport
	 * @param bShown true to draw navigation
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API void SetNavigationShownInGame(UWorld* World, bool bShown);

	/**
	 * Whether World's game viewport draws navigation: its Navigation show flag, which show Navigation toggles.
	 * Same raises as SetNavigationShownInGame, except the Shipping networked-game refusal: reading is allowed there.
	 * @param World a Play In Editor or game world shown in a game viewport
	 * @return the viewport's Navigation show flag; false after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API bool IsNavigationShownInGame(UWorld* World);

	/**
	 * Appends the generation debug data NavMesh kept for Tile to NavMesh's Visual Logger entry for the current frame, under LogNavigation at Log;
	 * dumps in one frame, and NavMesh's other logging in that frame, share the entry.
	 * The data is what the viewport draws for the tile with Tile Generation Debug on, at the positions generation produced (without the
	 * navmesh's Draw Offset). Triangles go in as one mesh per color, lines as one segment set per color, points as one point set per color,
	 * labels as world texts, and a text line counts each and gives the tile's build time.
	 * Select the tile and its stages in NavMesh's tile_generation_debug (get_editor_property, edit the copy, set_editor_property),
	 * then rebuild. The data holds the stages selected when the tile was last generated; a tile outside the selection keeps only its
	 * build times, so its entry has the text line and no shapes. As in the viewport, data kept after Tile Generation Debug is turned off,
	 * and data for the tile the ai.nav.GNavmeshDebugTileX/Y console variables select, is written too.
	 * Large tiles with heightfield stages selected make large entries.
	 * Read it back with LogVisualizerSubsystem.get_owner_name(NavMesh) and get_entries filtered to the LogNavigation category, which needs the
	 * Log Visualizer window open or its data capture on while the entry is written.
	 * Raises a script error when NavMesh is null or destroyed or not in a world, it holds no debug data for Tile (not generated since
	 * the navmesh was loaded or created, or removed since), the Visual Logger is not recording, AI logging is disabled, the data is
	 * inconsistent, the Visual Logger did not take the entry (LogNavigation at Log is not recorded), or the dump is compiled out (it needs
	 * WITH_RECAST, UE_DEBUG_RECORDING_USING_VLOG, ENABLE_VISUAL_LOG and RECAST_INTERNAL_DEBUG_DATA, which Shipping and Test builds lack).
	 * @param NavMesh the navmesh whose tile debug data is written
	 * @param Tile the tile's X and Y coordinates, as Draw Tile Labels shows them
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "Navigation|Debug")
	static NAVIGATIONSYSTEMEDITOR_API void DumpNavMeshTileDebugToVisualLogger(ARecastNavMesh* NavMesh, FIntPoint Tile);

	/**
	 * The links baked into World's navmesh, authored point links and generated jump links alike, as the viewport draws them with
	 * Show > Navigation: one record per link of every navmesh tile the draw covers (active tiles only when generation is
	 * restricted to them). A jump config with both a down and an up area yields two records between the same two points,
	 * and a link whose Left end is in reach of more than one layer of a layered tile is stored, drawn and listed once per layer.
	 * Segment links are not listed.
	 * Each record also holds the link's ends and direction as baked, which the viewport does not show.
	 * The RecastNavMesh display toggles (Draw Nav Links, Draw Failed and Valid NavLinks, Draw Disabled Generated NavLinks)
	 * filter the drawing, not this list, so it also holds links the viewport hides by default; filter on the record's flags.
	 * Visits every tile of the navmesh and gathers each tile's whole debug geometry to read its links: slow on a large navmesh;
	 * GetNavMeshLinksInRadius reads a part of it.
	 * The order follows the navmesh's tiles and is not stable across rebuilds. A navmesh that is not built returns an empty list.
	 * Raises a script error when World is null or destroyed or has no navigation system, for an unsupported AgentName,
	 * an agent without registered navigation data, navigation data that is not a Recast navmesh, or navmesh support compiled out.
	 * @param World the world whose navmesh is read; an editor or a Play In Editor world
	 * @param AgentName a supported agent's name, or None for the default agent
	 * @return the links; empty after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Links")
	static NAVIGATIONSYSTEMEDITOR_API TArray<FNavMeshLinkInfo> GetNavMeshLinks(UWorld* World, FName AgentName = NAME_None);

	/**
	 * The records GetNavMeshLinks returns for the links that have an end (Start, End, Left or Right) inside the disc of Radius
	 * around Location. Height is ignored. Reads only the navmesh tiles whose 2D footprint the disc's bounding square touches.
	 * A link is stored in the tile of its Left end, so this may miss a link that crosses a tile border: one whose Left end lies
	 * in a tile the square does not touch is not returned, although its other end is inside the disc. GetNavMeshLinks misses none.
	 * A disc that lies outside the navmesh, or a navmesh that is not built, returns an empty list.
	 * Raises a script error for the conditions GetNavMeshLinks raises for, a non-finite Location, a Radius that is not finite and
	 * positive, a disc covering more tiles than the navmesh allows in one rectangle, or a navmesh without a valid tile size.
	 * @param World the world whose navmesh is read; an editor or a Play In Editor world
	 * @param Location world-space center of the disc; finite
	 * @param Radius disc radius in world units; finite and greater than zero
	 * @param AgentName a supported agent's name, or None for the default agent
	 * @return the links; empty after a raise
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Links")
	static NAVIGATIONSYSTEMEDITOR_API TArray<FNavMeshLinkInfo> GetNavMeshLinksInRadius(UWorld* World, const FVector& Location, double Radius
		, FName AgentName = NAME_None);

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

	/** Whether World is an editor world whose navigation system can be recreated; false after raising a script error. */
	static bool IsRecreatableEditorWorldOrRaise(UWorld* World);

	/** The project's navigation system class default object, writable; null after raising a script error when it is not a NavigationSystemV1. */
	static UNavigationSystemV1* GetProjectNavigationSystemDefaultsOrRaise();

	/** World's game viewport; null after raising a script error when World is null or destroyed, is an editor world, or has none. */
	static UGameViewportClient* GetGameViewportOrRaise(UWorld* World);

	/** World's navigation system; null after raising a script error when World is null or destroyed or has none. */
	static UNavigationSystemV1* GetNavigationSystemOrRaise(UWorld* World);

	/**
	 * The navmesh of AgentName, or of the default agent for None.
	 * Null after raising a script error for an unknown agent, no registered data, data that is not a navmesh, or navmesh support compiled out.
	 * @param Purpose completes "Only navmesh navigation data <Purpose>" in the raise for data that is not a navmesh
	 */
	static ARecastNavMesh* GetNavMeshForAgentOrRaise(UNavigationSystemV1& NavSys, FName AgentName, const TCHAR* Purpose);

	/**
	 * The navmesh a query over the tiles QueryBox touches runs against.
	 * Null after raising a script error when the world is null or destroyed or has no navigation system, for a non-finite or non-positive radius,
	 * a non-finite or oversized box, the conditions GetNavMeshForAgentOrRaise raises for, or a navmesh without a tile size.
	 * @param Purpose passed to GetNavMeshForAgentOrRaise
	 * @param QueryKind completes "a <QueryKind> query visits at most" in the raise for an oversized box
	 */
	static ARecastNavMesh* GetNavMeshForTileQueryOrRaise(UWorld* World, const FBox& QueryBox, double Radius, FName AgentName, const TCHAR* Purpose
		, const TCHAR* QueryKind);
};
