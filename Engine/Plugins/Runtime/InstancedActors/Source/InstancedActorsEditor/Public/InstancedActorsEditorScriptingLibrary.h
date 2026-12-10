// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "GameplayTagContainer.h"
#include "InstancedActorsIndex.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Templates/SubclassOf.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "InstancedActorsEditorScriptingLibrary.generated.h"

#define UE_API INSTANCEDACTORSEDITOR_API

class AActor;
class AInstancedActorsManager;
class UInstancedActorsData;
class ULevel;
class UWorld;

/** One UInstancedActorsData of a manager, as IA.AuditInstances prints it. */
USTRUCT()
struct FInstancedActorsInstanceDataAudit
{
	GENERATED_BODY()

	/**
	 * The audited data object, weak: the audit is a snapshot and keeps nothing alive, so a held audit reads None here once the data
	 * object's manager is destroyed and collected. Not saved.
	 */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TWeakObjectPtr<UInstancedActorsData> InstanceData;

	UPROPERTY(meta = (PythonReadOnly))
	TSubclassOf<AActor> ActorClass;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumValidInstances = 0;

	/** Removed slots still occupying indices; IA.CompactInstances removes them. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumFreeInstances = 0;

	/**
	 * Manager-relative cumulative bounds of the live instances. With no live instances the box is invalid, or a point at the manager's
	 * origin for a data object loaded empty.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FBox LocalBounds = FBox(ForceInit);

	/**
	 * FInstancedActorsSettings::DebugToString(); empty until the manager initialized its instances, which a game world does from
	 * InitializeModifyAndSpawnEntities, deferred to the subsystem's tick by default (IA.DeferSpawnEntities).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FString CompiledSettings;
};

/** The state IA.AuditInstances prints for one manager, as data. */
USTRUCT()
struct FInstancedActorsManagerAudit
{
	GENERATED_BODY()

	/** The sum of PerClass; in a game world, removing an instance whose entity has spawned does not lower it. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumValidInstances = 0;

	/** Removed slots still occupying indices over every data object: the sum of PerClass. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumFreeInstances = 0;

	/** True while the manager's instances are Mass entities: set by InitializeModifyAndSpawnEntities, cleared by DespawnAllEntities. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasSpawnedEntities = false;

	/** World space; valid only once the manager registered with its subsystem (BeginPlay). */
	UPROPERTY(meta = (PythonReadOnly))
	FBox InstanceBounds = FBox(ForceInit);

	/** One entry per data object of the manager, in the manager's order (the order the classes were first added in). */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FInstancedActorsInstanceDataAudit> PerClass;
};

/** What an instance handle names: the parts of the name the viewport shows for a selected instance, "{manager}.{class}[{index}]". */
USTRUCT()
struct FInstancedActorsInstanceInfo
{
	GENERATED_BODY()

	/** The manager that owns the instance. Weak: the info keeps nothing alive. Not saved. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TWeakObjectPtr<AInstancedActorsManager> Manager;

	/** The manager's data object for the instance's class and tags. Weak, not saved. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TWeakObjectPtr<UInstancedActorsData> InstanceData;

	/** InstanceData's actor class. */
	UPROPERTY(meta = (PythonReadOnly))
	TSubclassOf<AActor> ActorClass;

	/** The instance's index in InstanceData: the number GetInstanceHandleByIndex takes and the viewport prints in "[n]". */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Index = INDEX_NONE;
};

/**
 * Script and MCP access to Instanced Actors editing, beside the plugin's own API.
 * Every editing entry validates its input with the rules the editor's viewport and menus apply, raises a script error for a refusal,
 * and runs the plugin's own edit inside one transaction with Modify() on the manager.
 * Instance edits (an add to an existing manager, a remove, a move, a duplicate) leave no undo record, consistent with the editor UI:
 * Ctrl+Z after one may undo an earlier, unrelated edit.
 * Undo does reverse the actors and managers that conversions and a manager-spawning add create or destroy; instances added to an
 * existing manager stay.
 * The reads open no transaction.
 */
UCLASS(MinimalAPI)
class UInstancedActorsEditorScriptingLibrary : public UBlueprintFunctionLibrary, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/**
	 * Adds an instance of ActorClass at InstanceTransform, in the manager of the grid cell it falls in, spawning the manager when the
	 * cell has none.
	 * Raises for a None Level, a level without a world, a game world, a world without the Instanced Actors subsystem, a map asset that is not
	 * writable, a locked level, a None, abstract or deprecated ActorClass, no manager class (ManagerClass None and no project default) or an abstract
	 * or deprecated one, a class without settings while IA.EditorEnforceActorClassSettingsPresence is 2 or more, a transform with NaN or infinity, a
	 * non-normalized rotation, a zero scale, a level without a World Partition of its own in a World Partition world (a non-partitioned level
	 * instance being edited), a loaded cell manager that has begun play, a full data object for the class and tags in the loaded cell manager, and
	 * when the plugin refused the add: a cell manager that exists on disk but is not loaded (a partially loaded World Partition map), which the
	 * plugin neither finds nor spawns and ensures on. A failed exemplar spawn asserts in the plugin.
	 * One transaction; not undoable unless it spawned the manager (see the class comment).
	 * @param Level                  The level that receives the manager; its world's subsystem adds the instance.
	 * @param AdditionalInstanceTags Gameplay tags appended to the class settings' tags; they select the manager's data object.
	 * @param ManagerClass           The manager class to spawn for a new cell; None uses the project default.
	 * @return The new instance; an invalid handle only after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API FInstancedActorsInstanceHandle InstanceActor(TSubclassOf<AActor> ActorClass, const FTransform& InstanceTransform, ULevel* Level
		, const FGameplayTagContainer& AdditionalInstanceTags, TSubclassOf<AInstancedActorsManager> ManagerClass = nullptr);

	/**
	 * Removes the instance.
	 * Raises when InstanceHandle does not name a live instance, its manager is in a game world or has begun play, the manager locks
	 * its instances (bLockInstanceLocation, the default), the map asset is not writable, the level is locked, or the manager's world
	 * has no Instanced Actors subsystem.
	 * One transaction; not undoable (see the class comment).
	 * @param bDestroyManagerIfEmpty Destroy the manager when InstanceHandle was its last instance.
	 * @return true once the instance is removed; false after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API bool RemoveActorInstance(const FInstancedActorsInstanceHandle& InstanceHandle, bool bDestroyManagerIfEmpty = true);

	/**
	 * Moves the instance to Transform.
	 * Raises when InstanceHandle resolves to no manager, its manager is destroyed, in a game world or has begun play, the map asset is
	 * not writable, or the level is locked.
	 * Then the viewport's two move rules, in its order: the manager locks its instances (bLockInstanceLocation, the default), and the
	 * location leaves the manager's streaming bounds; a NaN transform or a non-normalized rotation is refused before the bounds test, a zero
	 * scale after it.
	 * A removed slot of a live manager is refused last.
	 * One transaction; not undoable (see the class comment).
	 * @param bWorldSpace Whether Transform is world space; otherwise it is relative to the manager.
	 * @return true once the instance moved; false after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API bool SetInstanceTransform(const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform& Transform, bool bWorldSpace);

	/**
	 * True when Handle names a live instance of a live data object on a live manager in a world.
	 * Stricter than FInstancedActorsInstanceHandle::IsValid(), which looks at neither the slot nor the manager: a removed instance, or
	 * one whose manager was destroyed or is in no world, is valid there and not live here.
	 * Never raises.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read", ScriptMethod = "IsLive"), Category = "InstancedActors")
	static UE_API bool IsLiveInstance(const FInstancedActorsInstanceHandle& Handle);

	/**
	 * The manager, data object, actor class and index Handle names.
	 * Does not look at the slot: a removed instance still reports; is_live() tells.
	 * Raises for a handle that names no data object (a default handle, or one whose data object is gone), a data object no manager
	 * holds, and a manager that is destroyed or no longer in a world.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read", ScriptMethod = "GetInfo"), Category = "InstancedActors")
	static UE_API FInstancedActorsInstanceInfo GetInstanceInfo(const FInstancedActorsInstanceHandle& Handle);

	/**
	 * Value equality: the same data object and index. Two handles whose data objects are both gone are equal when their indices are.
	 * Equal handles hash the same, so handles work as dict keys and in sets while their data objects live; a key stored before its data
	 * object was collected is not found afterwards, since the hash drops the data object once it is gone.
	 * Never raises.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "Equals", ScriptOperator = "=="), Category = "InstancedActors")
	static UE_API bool EqualEqual_InstanceHandle(const FInstancedActorsInstanceHandle& A, const FInstancedActorsInstanceHandle& B);

	/** The negation of EqualEqual_InstanceHandle. Never raises. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "NotEqual", ScriptOperator = "!="), Category = "InstancedActors")
	static UE_API bool NotEqual_InstanceHandle(const FInstancedActorsInstanceHandle& A, const FInstancedActorsInstanceHandle& B);

	/**
	 * The handle of the instance at Index in InstanceData.
	 * Raises for a None InstanceData, a data object no manager holds (the class default object, one made with new_object), a manager
	 * that is destroyed or no longer in a world, a data object with no instances, and an Index outside [0, number of instances), naming
	 * the range.
	 * A removed slot is in range: its handle is returned and is_live() is False for it.
	 * Works on a game-world manager after its entities spawned, where the Blueprint node "Get Instance Handle (by Index)" returns an
	 * empty handle for every index.
	 * @return The handle; an invalid handle only after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "InstancedActors")
	static UE_API FInstancedActorsInstanceHandle GetInstanceHandleByIndex(UInstancedActorsData* InstanceData, int32 Index);

	/**
	 * Whether ActorClass has an entry in the ActorClassSettingsRegistry: the check InstanceActor makes for
	 * IA.EditorEnforceActorClassSettingsPresence. At level 1 InstanceActor and ConvertActorsToInstancedActors add the instance of an
	 * unregistered class and only warn in the Message Log; call this to know.
	 * The registry must be loaded, or every class reads as unregistered, to this function and to InstanceActor alike: before it finished
	 * loading, and outside Play In Editor when the project delays data registries until then (bDelayLoadingDataRegistriesUntilPIE).
	 * At level 0 InstanceActor does not make the check; this function still answers.
	 * Asks the editor world's Instanced Actors subsystem; the answer is the same in every world.
	 * Raises for a None ActorClass, no editor world, and an editor world without the Instanced Actors subsystem (one created while
	 * Play In Editor runs).
	 * @param bIncludeSuperClasses Also accept an entry for one of ActorClass's super classes, as InstanceActor does.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "InstancedActors")
	static UE_API bool DoesActorClassHaveRegisteredSettings(TSubclassOf<AActor> ActorClass, bool bIncludeSuperClasses = true);

	/**
	 * The state IA.AuditInstances prints, as data; works on editor and game-world managers.
	 * Raises for a null or destroyed Manager.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "InstancedActors")
	static UE_API FInstancedActorsManagerAudit GetManagerAudit(const AInstancedActorsManager* Manager);

	/**
	 * Adds a new instance of the same class and tags at Source's transform, in Source's manager and data object, and returns its
	 * handle: what the viewport's Duplicate does.
	 * Raises when Source does not name a live instance, its manager is in a game world or has begun play, the manager locks its
	 * instances (bLockInstanceLocation, the default), the map asset is not writable, the level is locked, or the data object is full.
	 * One transaction; not undoable (see the class comment).
	 * @return The new instance; an invalid handle only after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API FInstancedActorsInstanceHandle DuplicateActorInstance(const FInstancedActorsInstanceHandle& Source);

	/**
	 * Replaces each actor with an instance of its class at its transform, destroys the actor, and returns the managers that received
	 * instances, each once.
	 * Class and transform only: components, property overrides and tags are not carried.
	 * Level receives the managers; None means the world's current level.
	 * All-or-nothing: the whole input is validated before anything changes.
	 * A failed add removes the instances already added (they stay as removed slots) and the managers spawned for them, and leaves every
	 * actor in place; inside a caller's transaction that transaction keeps the record. After the checks below the plugin's add fails only
	 * for a cell manager that exists on disk but is not loaded (a partially loaded World Partition map).
	 * Raises for a None, destroyed, repeated or world-less entry, an InstancedActorsManager, a world settings or level script actor or an
	 * actor the editor refuses to delete (the builder brush) in Actors, actors from more than one world, a Level of another world, a
	 * world without a current level when Level is None, a game world, a world without the Instanced Actors subsystem,
	 * a map asset that is not writable (the actors' levels and Level), a locked level (the actors' levels and Level), every refusal of
	 * InstanceActor for an actor's class and transform, a Level without a World Partition of its own in a World Partition world (a
	 * non-partitioned level instance being edited), a loaded cell manager that has begun play, an actor whose data object in the
	 * loaded cell manager is full, the actor whose add would overflow its data object counting the batch's own adds before it, and a
	 * failed add. A failed exemplar spawn asserts in the plugin.
	 * One transaction.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API TArray<AInstancedActorsManager*> ConvertActorsToInstancedActors(const TArray<AActor*>& Actors, ULevel* Level = nullptr);

	/**
	 * Spawns an actor per live instance of each manager at the instance's world transform, destroys the emptied managers, and returns
	 * the spawned actors.
	 * Per-instance tags are not carried.
	 * Level receives the actors; None means the world's current level.
	 * All-or-nothing: a failure to spawn destroys the actors already spawned and raises.
	 * Raises also for a None, destroyed, repeated or world-less entry, a manager the editor refuses to delete, managers from more than
	 * one world, a Level of another world, a locked level (the managers' levels and Level), a world without a current level when Level
	 * is None, a game world, a manager that has begun play, an instance class that is not placeable, a map asset that is not writable
	 * (the managers' levels and Level), and no editor.
	 * bLockInstanceLocation does not apply: conversion replaces the manager instead of editing its instances.
	 * One transaction.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API TArray<AActor*> ConvertInstancedActorsToActors(const TArray<AInstancedActorsManager*>& Managers, ULevel* Level = nullptr);

	/** The Instanced Actors instances among the level editor's selected elements, each once, in selection order; other elements are ignored. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "InstancedActors")
	static UE_API TArray<FInstancedActorsInstanceHandle> GetSelectedInstances();

	/**
	 * The Instanced Actors instance a static mesh instance element stands for.
	 * Raises for an unset handle, any other kind of element, and an element whose instance was removed.
	 * @param ElementHandle A static mesh instance element from UEngineElementsLibrary; for the level editor selection use GetSelectedInstances.
	 * @return The live instance the element stands for.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "InstancedActors")
	static UE_API FInstancedActorsInstanceHandle GetInstanceFromElementHandle(const FScriptTypedElementHandle& ElementHandle);

	/**
	 * Selects the instances in the level editor.
	 * Raises when static mesh instance elements are disabled (TypedElements.EnableSMInstanceElements), and for a handle that does not
	 * name a live instance, a manager outside an editor level, or a class with no static mesh preview, before anything is selected.
	 * @param Instances The instances to select; every one is validated first.
	 * @param bAppend   Keep the current selection and add Instances to it; false replaces it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API void SelectInstances(const TArray<FInstancedActorsInstanceHandle>& Instances, bool bAppend = false);

	/**
	 * Runs IA.AuditPersistence on World and returns the absolute path of the JSON file it wrote.
	 * Raises for a None or destroyed World, a world that is not a game world, a build without the command (no text archive support, or
	 * Instanced Actors debug compiled out), and when the file could not be written.
	 * A refusal made before the command runs (not a game world, no command) is also written to the Visual Logger (owner World, category
	 * LogInstancedActors, Error) while it records; a file the command could not create is recorded by the command itself.
	 * @param World The game world whose managers are audited.
	 * @return The absolute path of the audit file; empty only after a raise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable), Category = "InstancedActors")
	static UE_API FString AuditPersistence(UWorld* World);
};

#undef UE_API
