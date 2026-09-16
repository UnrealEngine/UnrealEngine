// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "SceneGraphToolsetTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "SceneGraphToolset.generated.h"

class UEntityPrefab;

/**
 * Read-only inspection of the Scene Graph: entity prefab assets, the prefabs they derive from, the entities and
 * components they contain, and the property overrides recorded on them.
 *
 * Prefabs are named either by full object path or by bare asset name; a bare name is resolved through the asset
 * registry and is an error when it is ambiguous. Trees are returned flat (see FSceneGraphEntityNode) and bounded by
 * MaxDepth and MaxNodes, so start with the defaults and widen only where the summary counts say there is more.
 *
 * Typical flow: ListPrefabs to find the asset, GetPrefabParentChain to see what it derives from, then DescribePrefab
 * for the tree and its overrides. Every result includes Coverage; only Complete establishes absence in the requested scope.
 */
UCLASS(BlueprintType, MinimalAPI)
class USceneGraphToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Lists entity prefab assets known to the asset registry, without loading them.
	 * @param NameFilter Case-insensitive substring of the asset name. Empty matches every prefab.
	 * @param MaxResults Cap on the number returned. Negative is unlimited; zero returns nothing.
	 * @return Matching prefabs and pre-limit count, with registry readiness and cap coverage.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphPrefabList ListPrefabs(const FString& NameFilter, int32 MaxResults = 200);

	/**
	 * Walks the prefabs a prefab derives from, nearest first, down to the native entity class.
	 * @param PrefabNameOrPath Full object path, or bare asset name if it is unique.
	 * @return Base prefabs and native base class. Coverage distinguishes a complete empty chain from failure.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphPrefabParentChain GetPrefabParentChain(const FString& PrefabNameOrPath);

	/**
	 * Describes a prefab asset: its inheritance chain, its entity tree with each entity's origin (authored here,
	 * inherited from a base prefab, or part of a nested prefab instance), the components on each entity, and the
	 * property overrides recorded against the archetypes.
	 * @param PrefabNameOrPath Full object path, or bare asset name if it is unique.
	 * @param MaxDepth Deepest level to return, root being 0. Negative means unlimited.
	 * @param MaxNodes Cap on returned entities. The walk stops there and bTruncated is set. Negative is unlimited; zero
	 *        returns the summary counts and no nodes.
	 * @param bIncludeOverrides Return the per-property override lists. Off returns only the summary state per object;
	 *        the override counts and each property's bOverridden are unaffected either way.
	 * @param bDescendIntoNestedInstances Walk into the contents of nested prefab instances. Off lists their roots only,
	 *        since their contents belong to the other prefab and are better read by describing it directly.
	 * @param bIncludeProperties Also return every reflected property value on each entity and component, as text.
	 *        Large; ask for it on a bounded walk.
	 * @param bIncludeSubobjects Also list the objects outered to each entity and component -- Verse asset-reference
	 *        wrappers and the like. They are always counted in ObjectClassCounts; this returns them one by one.
	 * @return Description and Coverage, including depth/nested omissions and unavailable metadata. Source errors raise a script error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphPrefabDescription DescribePrefab(const FString& PrefabNameOrPath, int32 MaxDepth = -1, int32 MaxNodes = 500,
		bool bIncludeOverrides = true, bool bDescendIntoNestedInstances = false, bool bIncludeProperties = false, bool bIncludeSubobjects = false);

	/**
	 * Lists the scene graph root of every level open for editing, with the size of what hangs off it.
	 * @return Loaded level roots and counts with explicit coverage; failures also raise a script error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphWorldRoots ListWorldRoots();

	/**
	 * Walks the entities placed in the loaded levels, in the same node encoding DescribePrefab uses. With overrides
	 * included, every node's Overrides are the deltas the level records against the prefab archetype -- the per-instance
	 * changes a prefab description cannot see.
	 * @param RootEntityPath Full object path of the entity to start from. Empty walks every loaded level from its root.
	 * @param MaxDepth Deepest level to return, roots being 0. Negative means unlimited.
	 * @param MaxNodes Cap on returned entities. The walk stops there and bTruncated is set. Negative is unlimited; zero
	 *        returns the per-level summary counts and no nodes.
	 * @param bIncludeOverrides Return the per-property override lists. Off returns only the summary state per object;
	 *        the override counts and each property's bOverridden are unaffected either way.
	 * @param bDescendIntoNestedInstances Walk into placed prefab instances. Off lists their roots only.
	 * @param bIncludeProperties Also return every reflected property value on each entity and component, as text.
	 *        Large; ask for it on a bounded walk.
	 * @param bIncludeSubobjects Also list the objects outered to each entity and component -- Verse asset-reference
	 *        wrappers and the like. They are always counted in ObjectClassCounts; this returns them one by one.
	 * @return Tree and Coverage. Explicit roots must belong to a loaded editor level; invalid sources raise a script error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphWorldTree GetWorldEntityTree(const FString& RootEntityPath, int32 MaxDepth = -1, int32 MaxNodes = 5000,
		bool bIncludeOverrides = true, bool bDescendIntoNestedInstances = true, bool bIncludeProperties = false, bool bIncludeSubobjects = false);

	/**
	 * Lists the instanced-static-mesh components in the loaded levels and projects what they would cost as entities.
	 *
	 * Content that was moved out of the scene graph into instanced actors is invisible to every entity walk -- the
	 * large instanced crowds are the worked example. This reports that content in terms comparable to a world walk, so the two
	 * representations of the same geometry can be put side by side: NumObjectsTotal from GetWorldEntityTree is measured,
	 * AsEntities.NumObjectsTotal here is a projection from a stated model.
	 *
	 * Reads the loaded editor levels only. Instanced actors in World Partition are per-actor packages, so anything whose
	 * cell is not loaded is simply absent rather than reported as empty.
	 *
	 * @param NameFilter Case-insensitive substring matched against the actor label, actor path, component name and mesh
	 *        path. Empty reports everything.
	 * @param MaxInstanceTransforms Per component, how many instance transforms to return. Zero returns none, which is
	 *        the right answer for an overview: a single crowd component holds tens of thousands. Negative is unlimited.
	 * @param MaxPopulations Cap on reported components. The sweep stops there and bTruncated is set.
	 * @return The populations and the projection. On error, a script error is raised and the result is empty.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphInstancedMeshReport ListInstancedMeshPopulations(const FString& NameFilter, int32 MaxInstanceTransforms = 0,
		int32 MaxPopulations = 500);

	/**
	 * Finds every placement of a prefab in the loaded levels, including placements nested inside other prefab instances.
	 * @param PrefabNameOrPath Full object path, or bare asset name if it is unique.
	 * @return Instance roots and coverage, including exact paths and recorded root override state.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphPrefabInstances ListPrefabInstances(const FString& PrefabNameOrPath);

	/**
	 * Follows a loaded object's exact archetype chain, including intermediate prefab templates and owning CDOs.
	 * This is object inheritance, not just the class/base-prefab chain. Does not explicitly load assets or change tracking.
	 * @param ObjectPath Full path of an already-loaded entity, component, subobject or CDO.
	 * @param MaxChainDepth Maximum returned objects in the chain, including the source; must be positive.
	 * @param bIncludeOverrides Include recorded property override operations at each step.
	 * @param bIncludeProperties Include live reflected property text at each step. Potentially large; not on-disk bytes.
	 * @return Source chain plus unique object records, owning CDO/prefab and package metadata. Incomplete chains are flagged.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphArchetypeReport GetObjectArchetypeChain(const FString& ObjectPath, int32 MaxChainDepth = 64,
		bool bIncludeOverrides = true, bool bIncludeProperties = false);

	/**
	 * Surveys exact archetype chains for loaded scene entities and optionally their components and owned subobjects.
	 * Shared templates/CDOs are emitted once. Sources retain separate identities and chains for inheritance analysis.
	 * @param RootEntityPath Full path of a loaded editor-world entity; empty walks all loaded level roots.
	 * @param MaxEntities Maximum source entities visited. Negative is unlimited; zero returns no sources.
	 * @param MaxObjects Maximum unique object records including archetypes. Negative is unlimited; zero returns no sources.
	 * @param MaxChainDepth Maximum objects per chain including the source; must be positive.
	 * @param bIncludeComponents Include a separate chain for each component on each visited entity.
	 * @param bIncludeSubobjects Include other owned subobjects recursively, respecting entity/component boundaries.
	 * @param bIncludeOverrides Include recorded override operations; counts and tracking state are always reported.
	 * @param bIncludeProperties Include live reflected property text for every record. Prefer the single-object API for this.
	 * @return Deduplicated inheritance graph for returned sources. Limits, incomplete chains and dirty storage packages are explicit.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphArchetypeReport GetWorldArchetypeGraph(const FString& RootEntityPath, int32 MaxEntities = 5000, int32 MaxObjects = 50000,
		int32 MaxChainDepth = 64, bool bIncludeComponents = true, bool bIncludeSubobjects = false, bool bIncludeOverrides = true,
		bool bIncludeProperties = false);

	/**
	 * Surveys a prefab CDO tree and exact archetype chains, including independently authored nested templates.
	 * Loads the requested prefab if necessary, like DescribePrefab; does not modify or save it.
	 * @param PrefabNameOrPath Full prefab asset path, or a unique bare asset name.
	 * @param MaxEntities Maximum source entities in the CDO tree. Negative is unlimited; zero returns none.
	 * @param MaxObjects Maximum unique records including archetypes. Negative is unlimited; zero returns none.
	 * @param MaxChainDepth Positive maximum objects per chain, including the source.
	 * @param bIncludeComponents Include chains for attached components.
	 * @param bIncludeSubobjects Include owned subobjects, including asset wrappers.
	 * @param bIncludeOverrides Include recorded override operations; counts/tracking are always returned.
	 * @param bIncludeProperties Include live reflected values, potentially large; not disk byte accounting.
	 * @return Deduplicated inheritance evidence for the candidate prefab's editable template tree.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphArchetypeReport GetPrefabArchetypeGraph(const FString& PrefabNameOrPath, int32 MaxEntities = 5000, int32 MaxObjects = 50000,
		int32 MaxChainDepth = 64, bool bIncludeComponents = true, bool bIncludeSubobjects = true, bool bIncludeOverrides = true,
		bool bIncludeProperties = false);

	/**
	 * Gathers candidate packing impact: derived prefabs, direct package references/dependencies, registry disk sizes,
	 * public exposure and matching loaded placements with root override counts. Does not enforce a packing policy.
	 * Loads only the requested candidate explicitly. Derived prefab metadata is read without loading those assets.
	 * @param PrefabNameOrPath Full prefab asset path, or a unique bare name.
	 * @param MaxResults Cap applied independently to each result list. Negative is unlimited; zero returns metadata only.
	 * @return Evidence and coverage flags. Follow up with prefab/world archetype graphs for descendant overrides.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SceneGraphToolset")
	static FSceneGraphPrefabPackingContext GetPrefabPackingContext(const FString& PrefabNameOrPath, int32 MaxResults = 200);

private:
	/** Resolves a name or path to a loaded prefab, raising a script error and returning null when it cannot */
	static UEntityPrefab* ResolvePrefab(const FString& PrefabNameOrPath);
};
