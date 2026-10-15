// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Transform.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/SubclassOf.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "SceneGraphEditorSubsystem.generated.h"

class UEntityPrefab;

/**
 * Editor subsystem that inspects and edits the Verse Scene Graph, both placed in the editor world and inside prefab assets.
 *
 * A result carries Coverage only when it can be partial; one without it is complete whenever the call did not raise.
 *
 * Given entities from a prefab asset's contents, the entity tools edit the prefab rather than a placed hierarchy.
 * Those edits reach placed instances only once ApplyPrefabEdits recompiles the prefab.
 *
 * To show a mesh, attach the component class Verse generates for that mesh asset, not the bare mesh_component, which has no mesh.
 * That class is named after the asset (e.g. SM_Chair), so ListComponentClasses finds it by the asset's name.
 */
UCLASS(MinimalAPI)
class USceneGraphEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}

	virtual UObject* ResolveToolDispatchTarget() const override;

	/**
	 * Lists the scene graph root of every level open for editing, with the size of what hangs off it.
	 * @return Loaded level roots and counts with explicit coverage; failures also raise a script error.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphWorldRoots ListWorldRoots() const;

	/**
	 * Find Verse entities in the current editor scene, optionally scoped and filtered.
	 *
	 * @param RootEntity An entity to list under; omit to list from the root of every loaded level.
	 *        A prefab's contents are only reachable by passing its root entity here.
	 * @param bRecursive Whole subtree when true; immediate children when false.
	 * @param NameFilter Case-insensitive substring matched against each entity's friendly name; empty matches all.
	 * @return One entry per matching entity.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	TArray<FSceneGraphEntityInfo> FindEntities(
		UBaseEntity* RootEntity = nullptr,
		bool bRecursive = true,
		const FString& NameFilter = TEXT("")) const;

	/**
	 * List the components attached to a Verse entity.
	 *
	 * @param Entity The target entity.
	 * @return One entry per component.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	TArray<FSceneGraphEntityComponentInfo> GetComponents(UBaseEntity* Entity) const;

	/**
	 * List the concrete Verse entity classes that can be instantiated (verse::entity subclasses),
	 * optionally filtered. Covers loaded classes (including a just-built, unsaved Verse class), unloaded
	 * prefab classes, and verse::entity itself. Loaded classes the editor does not offer are omitted.
	 *
	 * @param NameFilter Case-insensitive substring matched against each class's friendly name;
	 *        empty matches all.
	 * @return One entry per matching class.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphClassList ListEntityClasses(const FString& NameFilter = TEXT("")) const;

	/**
	 * List the concrete Verse component classes that can be attached (verse::component subclasses),
	 * optionally filtered. Covers loaded classes (including a just-built, unsaved Verse class) and
	 * unloaded prefab classes. Loaded classes the editor does not offer are omitted.
	 *
	 * @param NameFilter Case-insensitive substring matched against each class's friendly name;
	 *        empty matches all.
	 * @return One entry per matching class.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphClassList ListComponentClasses(const FString& NameFilter = TEXT("")) const;

	/**
	 * Create a Verse entity in the current editor scene.
	 *
	 * @param EntityClass The entity class to instantiate (a verse::entity subclass). Classes the editor
	 *        does not offer are refused.
	 * @param Transform World transform for the new entity (a transform component is added for it);
	 *        relative to the prefab root when creating inside a prefab.
	 * @param Name Desired entity name; empty auto-generates one. Treated as a prefix inside a prefab.
	 * @param ParentEntity The entity to create under; omit to create at the persistent level's root.
	 *        Required to create inside a prefab, which has no level to fall back on.
	 * @return The created entity.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphEntityInfo CreateEntity(
		TSubclassOf<UBaseEntity> EntityClass,
		const FTransform& Transform,
		const FString& Name = TEXT(""),
		UBaseEntity* ParentEntity = nullptr);

	/**
	 * Attach a component to a Verse entity.
	 *
	 * @param Entity The target entity.
	 * @param ComponentClass The component class to attach (a verse::component subclass). Classes the
	 *        editor does not offer are refused.
	 * @return The attached component. Only one component per type is allowed (including subclasses).
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphEntityComponentInfo AddComponent(UBaseEntity* Entity, TSubclassOf<UBaseComponent> ComponentClass);

	/**
	 * Delete a Verse entity from the current editor scene. Also destroys its child entities and components.
	 *
	 * @param Entity The target entity. Roots the engine owns, a prefab's own root entity, and entities
	 *        inherited from a prefab instance, cannot be deleted.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	void DeleteEntity(UBaseEntity* Entity);

	/**
	 * Remove a component from a Verse entity.
	 *
	 * @param Entity The target entity.
	 * @param ComponentClass The component class to remove (a verse::component subclass).
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	void RemoveComponent(UBaseEntity* Entity, TSubclassOf<UBaseComponent> ComponentClass);

	/**
	 * Get a Verse entity's world transform.
	 *
	 * @param Entity The target entity. An entity with no transform component reports its parent's world transform.
	 * @return The entity's world-space transform, or its transform relative to the prefab root when
	 *         the entity belongs to a prefab.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FTransform GetEntityTransform(UBaseEntity* Entity) const;

	/**
	 * Set a Verse entity's world transform (adds a transform component if it has none).
	 *
	 * @param Entity The target entity.
	 * @param Transform The new world-space transform, or relative to the prefab root when the entity
	 *        belongs to a prefab.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	void SetEntityTransform(UBaseEntity* Entity, const FTransform& Transform);

	/**
	 * Move a Verse entity under a different parent, keeping its identity and world transform.
	 *
	 * @param Entity The entity to move. Engine-owned roots, a prefab's own root, and entities
	 *        inherited from a prefab instance are refused.
	 * @param NewParent The entity to move it under; omit for its own hierarchy's root: the level
	 *        root, or the prefab root inside a prefab.
	 * @return The moved entity.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphEntityInfo ReparentEntity(UBaseEntity* Entity, UBaseEntity* NewParent = nullptr);

	/**
	 * Rename a Verse entity, changing the label the outliner shows.
	 *
	 * @param Entity The target entity. A prefab's own root, entities inherited from a prefab
	 *        instance, and engine-owned roots are refused.
	 * @param NewName The new name. Omit the uniquifying suffix; the entity keeps its own.
	 * @return The renamed entity.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphEntityInfo RenameEntity(UBaseEntity* Entity, const FString& NewName);

	/**
	 * Create an empty Verse prefab asset.
	 *
	 * @param FolderPath Folder under the open level's content root, e.g. "Prefabs/Enemies"; empty for the root.
	 *        An unsaved level resolves under /Game. A path that already starts with a mounted root is used as-is.
	 * @param AssetName Name for the new asset; nothing may exist at that path yet.
	 * @param ParentClass Entity class the prefab derives from; omit to derive from the entity base. Also
	 *        accepts verse::simulation_entity for a simulation prefab, or another prefab's class.
	 * @return The created prefab, unsaved.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphPrefabInfo CreatePrefab(
		const FString& FolderPath,
		const FString& AssetName,
		TSubclassOf<UBaseEntity> ParentClass = nullptr);

	/**
	 * Create a Verse prefab asset out of entities already placed in the scene. The entities move into
	 * the prefab and are replaced in the scene by an instance of it.
	 *
	 * @param Entities The entities to build the prefab from; they must be siblings of one another.
	 * @param FolderPath Folder under the open level's content root, e.g. "Prefabs/Enemies"; empty for the root.
	 *        An unsaved level resolves under /Game. A path that already starts with a mounted root is used as-is.
	 * @param AssetName Name for the new asset; nothing may exist at that path yet.
	 * @return The created prefab, unsaved.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphPrefabInfo CreatePrefabFromEntities(
		const TArray<UBaseEntity*>& Entities,
		const FString& FolderPath,
		const FString& AssetName);

	/**
	 * Lists entity prefab assets known to the asset registry, without loading them.
	 * @param NameFilter Case-insensitive substring of the asset name. Empty matches every prefab.
	 * @param MaxResults Cap on the number returned. Negative is unlimited; zero returns nothing.
	 * @return Matching prefabs and pre-limit count, with registry readiness and cap coverage.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphPrefabList ListPrefabs(const FString& NameFilter = TEXT(""), int32 MaxResults = 200) const;

	/**
	 * Read a prefab asset's handles, to edit its contents or place an instance of it.
	 *
	 * @param Prefab The target prefab asset.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphPrefabInfo GetPrefab(UEntityPrefab* Prefab) const;

	/**
	 * Find the prefab an entity comes from. The entity can be a placed instance, an entity inherited
	 * from one, or part of a prefab's own contents. Nested prefabs resolve to the innermost one.
	 *
	 * @param Entity The target entity.
	 * @return The prefab the entity comes from. Raises if it comes from none.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphPrefabInfo GetPrefabForEntity(UBaseEntity* Entity) const;

	/**
	 * Walks the prefabs a prefab derives from, nearest first, down to the native entity class.
	 * @param Prefab The prefab asset to start from.
	 * @return Base prefabs and the native base class. The chain is empty when the prefab derives from a native class directly.
	 *         Raises on a null or invalid prefab and on one with no generated class, so an empty chain is never one of those.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	FSceneGraphPrefabParentChain GetPrefabParentChain(UEntityPrefab* Prefab) const;

	/**
	 * Recompile a prefab so that edits to its contents reach its already-placed instances.
	 * Not undoable, and does not save the asset.
	 *
	 * @param Prefab The target prefab asset.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	void ApplyPrefabEdits(UEntityPrefab* Prefab);

	/**
	 * Discard a placed prefab instance's local changes, restoring it to the prefab's own layout. Entities
	 * and components added to the instance are removed, and ones removed from it come back.
	 *
	 * @param Entity The prefab instance's root entity, as placed in a level.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	void ResetPrefabInstance(UBaseEntity* Entity);

	/**
	 * Detach a placed prefab instance from its prefab, leaving a plain entity with the same contents.
	 * Later edits to the prefab no longer reach it.
	 *
	 * @param Entity The prefab instance's root entity, as placed in a level.
	 * @return The plain entity that replaces it, now of the base entity class rather than the prefab's.
	 *         The passed entity is recreated, so this handle supersedes it.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	FSceneGraphEntityInfo BreakPrefabInstance(UBaseEntity* Entity);

	/**
	 * List a placed prefab instance's local changes: what differs between it and its prefab. A change
	 * recorded on an outer prefab rather than on the instance itself is not reported.
	 *
	 * @param Entity The prefab instance's root entity, as placed in a level.
	 * @return One entry per change. Empty when the instance matches its prefab.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	TArray<FSceneGraphPrefabOverride> GetPrefabOverrides(UBaseEntity* Entity) const;
};
