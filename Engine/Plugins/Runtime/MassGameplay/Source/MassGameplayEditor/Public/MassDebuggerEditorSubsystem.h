// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Mass/EntityHandle.h"
#include "UObject/ObjectPtr.h"

#include "MassDebuggerEditorSubsystem.generated.h"

#define UE_API MASSGAMEPLAYEDITOR_API

class UClass;
class UMassAgentComponent;
class UScriptStruct;
class UWorld;

/** A processor in a Mass processing phase, as the phase runs it. */
USTRUCT(meta = (PythonType))
struct FMassPhaseProcessorInfo
{
	GENERATED_BODY()

	/** The processor's name, as the Mass Debugger shows it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ProcessorName;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UClass> ProcessorClass = nullptr;

	/** The group processor that holds this processor inside the phase; None when the phase holds it directly. */
	UPROPERTY(meta = (PythonReadOnly))
	FName GroupName;

	/**
	 * The names of the processors of the same phase that this one waits for, as the dependency solver linked them. Empty when Mass runs
	 * single-threaded (MASS_DO_PARALLEL off), where the phase runs its processors one after another in this order.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Dependencies;

	/**
	 * The systems the processor's own requirements read, as the Mass Debugger's Processor Requirements show them, besides what its queries
	 * need: a subsystem's class name, e.g. "MassSignalSubsystem", or the system type's name for a system that is no subsystem.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> ReadSystems;

	/** The systems the processor's own requirements write, named as ReadSystems names them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> WriteSystems;
};

/**
 * One entity query of a Mass processor: what it reads and writes and which archetypes it matches, as the Mass Debugger's Processors view
 * shows them. The access lists are what the dependency solver uses; elements an entity must not have are in none of them.
 */
USTRUCT(meta = (PythonType))
struct FMassProcessorQueryInfo
{
	GENERATED_BODY()

	/** Fragment, chunk fragment, shared fragment and const shared fragment types the query reads, optional ones included. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> ReadElements;

	/**
	 * Fragment, chunk fragment and shared fragment types the query writes, optional ones included, the sparse elements it uses, and the
	 * elements of the entities the query creates.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> WriteElements;

	/** Tags an entity needs all of, and the tags of the entities the query creates. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> AllTags;

	/** Tags an entity needs at least one of. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> AnyTags;

	/** Tags an entity must not have. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> NoneTags;

	/**
	 * Sparse fragment and tag types an entity needs all of. Entities carry sparse elements individually, so the query checks these per
	 * entity, besides its archetype matching.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> AllSparseElements;

	/** Sparse fragment and tag types an entity needs at least one of, checked per entity apart from AnyTags. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> AnySparseElements;

	/** Sparse fragment and tag types an entity must not have, checked per entity. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> NoneSparseElements;

	/** Named as FMassPhaseProcessorInfo.ReadSystems names them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> ReadSystems;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> WriteSystems;

	/** The names of the archetypes the query matches, as GetArchetypes lists them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> MatchingArchetypes;

	/** The entities of the matching archetypes; with sparse element requirements, the query processes only those of them that meet them. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 MatchingEntityCount = 0;
};

/** A Mass archetype in a world: its entities, memory and composition, as the Mass Debugger's Archetypes view shows them. */
USTRUCT(meta = (PythonType))
struct FMassArchetypeInfo
{
	GENERATED_BODY()

	/** The archetype's names: the names of the entity configs whose agents share it, or a "0x..." identifier for an unnamed archetype. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FName> Names;

	UPROPERTY(meta = (PythonReadOnly))
	int32 EntityCount = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 EntitiesPerChunk = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 ChunkCount = 0;

	/** Memory the archetype has allocated, in bytes. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 AllocatedBytes = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int64 BytesPerEntity = 0;

	/** Memory allocated for entities that holds none, in bytes. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 WastedEntityBytes = 0;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> Fragments;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> Tags;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> ChunkFragments;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> SharedFragments;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> ConstSharedFragments;

	/**
	 * Sparse fragment and tag types, which entities carry individually without changing archetype: from GetArchetypes, every one
	 * some entity of the archetype carries; from GetEntityArchetype, the ones that entity carries.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UScriptStruct>> SparseElements;
};

/** A requirement of a Mass Debugger query: a fragment or tag type, and how the query needs it, as the Query Editor sets them. */
USTRUCT(meta = (PythonType))
struct FMassDebuggerQueryRequirement
{
	GENERATED_BODY()

	/** A fragment struct (sparse ones included) in a query's Fragments; a tag struct in its Tags. */
	UPROPERTY(meta = (PythonReadWrite))
	TObjectPtr<UScriptStruct> StructType = nullptr;

	/** "ReadOnly", "ReadWrite" or "None"; tags have no access. */
	UPROPERTY(meta = (PythonReadWrite))
	FName Access = "ReadOnly";

	/** "All", "Any", "None" or "Optional". */
	UPROPERTY(meta = (PythonReadWrite))
	FName Presence = "All";
};

/** A query of the Mass Debugger's Query Editor. */
USTRUCT(meta = (PythonType))
struct FMassDebuggerQuery
{
	GENERATED_BODY()

	/** The name the Query Editor lists the query by; saving drops spaces around it and replaces the saved query of the same name, ignoring case. */
	UPROPERTY(meta = (PythonReadWrite))
	FString Name;

	/** A type listed more than once counts once, by its first requirement, as in the Query Editor. */
	UPROPERTY(meta = (PythonReadWrite))
	TArray<FMassDebuggerQueryRequirement> Fragments;

	UPROPERTY(meta = (PythonReadWrite))
	TArray<FMassDebuggerQueryRequirement> Tags;
};

/**
 * A Mass agent component's state, as the Gameplay Debugger's Mass category shows it for a picked actor ("Type: AGENT / PUPPET"):
 * an agent's actor creates its own Mass entity, while a puppet's actor is driven by an existing entity, e.g. an actor Mass
 * representation spawned for it.
 */
USTRUCT(meta = (PythonType))
struct FMassAgentComponentInfo
{
	GENERATED_BODY()

	/** The component's entity handle; unset while it has none. */
	UPROPERTY(meta = (PythonReadOnly))
	FMassEntityHandle Entity;

	/** Whether Entity is a live entity of the component's world. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasEntity = false;

	/**
	 * Whether the actor is a puppet rather than an agent, as UMassAgentComponent::IsPuppet and the Gameplay Debugger's Mass category
	 * report it; a puppet waiting for its entity's fragments counts. A client's replicated puppet that still waits for replication, or
	 * lost its entity, shows only in State (PuppetPendingReplication, PuppetReplicatedOrphan).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsPuppet = false;

	/**
	 * The component's state: None, EntityPendingCreation, EntityCreated, PuppetPendingInitialization, PuppetInitialized, PuppetPaused,
	 * PuppetPendingReplication or PuppetReplicatedOrphan.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FName State;
};

/**
 * Editor scripting for the Mass runtime state the Mass Debugger shows: the processor order of each processing phase,
 * archetypes, entities and fragment values, read from a world, e.g. the PIE world. Python only.
 * Reads take a snapshot when called; nothing is cached or kept up to date between calls.
 */
UCLASS(MinimalAPI)
class UMassDebuggerEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * The most entity indices SetDebugEntityRange marks at once. The Mass Gameplay Debugger category reserves and walks the whole
	 * range when it picks an entity from it, so an unbounded range can exhaust memory.
	 */
	static constexpr int32 MaxDebugEntityRangeSize = 65536;

	/**
	 * @param World A world that runs the Mass simulation, e.g. unreal.UnrealEditorSubsystem().get_game_world() during PIE.
	 * @return The names of the Mass processing phases the world runs, e.g. "PrePhysics".
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FName> GetProcessingPhaseNames(UWorld* World) const;

	/**
	 * The processors of a processing phase, in the order the world's simulation runs them: the order the dependency solver
	 * gave them, without the processors it left out because no archetype matches them or the inactive ones execution skips. The Mass settings page lists a phase's
	 * processors by name instead. Empty until the phase has run once.
	 * @param World A world that runs the Mass simulation.
	 * @param PhaseName A phase GetProcessingPhaseNames lists.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassPhaseProcessorInfo> GetPhaseProcessorOrder(UWorld* World, FName PhaseName) const;

	/**
	 * @param World A world that runs the Mass simulation.
	 * @param PhaseName A phase GetProcessingPhaseNames lists.
	 * @param ProcessorName A processor GetPhaseProcessorOrder lists for that phase.
	 * @return The processor's entity queries, with the archetypes each matches now.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassProcessorQueryInfo> GetProcessorQueries(UWorld* World, FName PhaseName, const FString& ProcessorName) const;

	/**
	 * Which of a processor's queries the entity's archetype fails, and why: the Mass Debugger's "Why not entity" text for each, e.g.
	 * "Missing required fragments: ...". The processor still runs on the entity through any query its archetype matches; filters a query
	 * applies to chunks or sparse elements at execution are not part of the check.
	 * @param World A world that runs the Mass simulation.
	 * @param PhaseName A phase GetProcessingPhaseNames lists.
	 * @param ProcessorName A processor GetPhaseProcessorOrder lists for that phase.
	 * @param Entity An entity of the world.
	 * @return One text per query the entity fails, starting "Query <index>:" with the query's index in GetProcessorQueries; empty when
	 * every query matches the entity.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FString> GetProcessorSkipReasons(UWorld* World, FName PhaseName, const FString& ProcessorName, FMassEntityHandle Entity) const;

	/**
	 * Makes an entity the world's selected Mass entity, as mass.debug.DebugEntity does: the Mass Debugger tests it against processor
	 * queries and Mass debug drawing shows it. Mass debug drawing marks the entity's index in every world, and until cleared, as the
	 * console command does.
	 * @param World The world the entity is in.
	 * @param Entity An entity of the world.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void SelectEntity(UWorld* World, FMassEntityHandle Entity) const;

	/**
	 * Clears the world's selected Mass entity and the debugged entity index, as mass.debug.ResetDebugEntity does.
	 * @param World A world with Mass entities.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void ClearSelectedEntity(UWorld* World) const;

	/**
	 * @param World A world with Mass entities.
	 * @return The world's selected Mass entity; an unset handle when none is selected.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API FMassEntityHandle GetSelectedEntity(UWorld* World) const;

	/**
	 * Marks a range of entity indices as debugged, as mass.debug.SetDebugEntityRange does: Mass debug drawing and the Visual Logger
	 * output Mass processors limit to debugged entities (e.g. avoidance and steering) cover every entity whose index is in the range, in
	 * every world, until cleared. The range covers every index between the two, whichever entities hold them.
	 * Replaces the index SelectEntity marks; the selected entity GetSelectedEntity returns stays as it is. Selecting an entity again
	 * (SelectEntity, mass.debug.DebugEntity, the Mass Debugger or the Gameplay Debugger's Mass category picking one) replaces the range
	 * with that entity's index.
	 * @param FirstIndex The first entity index (an entity handle's index).
	 * @param LastIndex The last entity index: at least FirstIndex, at most MaxDebugEntityRangeSize - 1 above it, and below MAX_int32.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void SetDebugEntityRange(int32 FirstIndex, int32 LastIndex) const;

	/** Clears the debugged entity index range, as mass.debug.ResetDebugEntity does. ClearSelectedEntity also clears the selected entity. */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void ClearDebugEntityRange() const;

	/**
	 * The debugged entity index range, as SetDebugEntityRange, SelectEntity (one index) or the mass.debug console commands set it.
	 * @param OutFirstIndex The first debugged entity index.
	 * @param OutLastIndex The last debugged entity index.
	 * @return Whether a range is set; the indices are not meaningful when it is not.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API bool GetDebugEntityRange(int32& OutFirstIndex, int32& OutLastIndex) const;

	/**
	 * Sets whether Mass navigation (avoidance, steering, path following) writes every entity's debug data to the Visual Logger while it
	 * records, instead of only the debugged entities, as the console variable ai.mass.debug.LogEverythingWhenRecording does.
	 * Needs the MassAI plugin, whose MassNavigation module owns the switch.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void SetLogEverythingWhenRecording(bool bLogEverything) const;

	/** @return Whether Mass navigation writes every entity's debug data to the Visual Logger while it records. Needs the MassAI plugin. */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API bool GetLogEverythingWhenRecording() const;

	/**
	 * Opens the Mass Debugger window and points it at the world's Mass simulation, as picking the world in its environment list does.
	 * Needs the editor's user interface, so not in a commandlet.
	 * @param World A game, editor or PIE world with Mass entities, the worlds the window lists.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void OpenDebuggerWindow(UWorld* World) const;

	/** @return The world the open Mass Debugger window shows; None when the window is closed or shows no live world's Mass simulation. */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API UWorld* GetDebuggerWindowWorld() const;

	/**
	 * The queries the Mass Debugger's Query Editor saved, in Saved/MassDebugger/Queries.json. Requirements whose struct no longer exists
	 * are left out, as the Query Editor leaves them out.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassDebuggerQuery> GetSavedQueries() const;

	/** @param Name A name GetSavedQueries lists, matched ignoring case. */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API FMassDebuggerQuery GetSavedQuery(const FString& Name) const;

	/**
	 * Saves a query as the Query Editor's Save does: replaces the saved query of that name, or adds it. An open Mass Debugger window
	 * lists it at once, replacing a listed query of that name.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void SaveQuery(const FMassDebuggerQuery& Query) const;

	/**
	 * Removes a saved query from the file and from an open Mass Debugger window.
	 * @param Name A name GetSavedQueries lists, matched ignoring case.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API void RemoveSavedQuery(const FString& Name) const;

	/**
	 * The entities a query matches: the entities of every archetype that meets the query's requirements, as the Query Editor's View
	 * Entities lists them, less those that fail its sparse element requirements, which entities carry individually.
	 * @param World A world with Mass entities.
	 * @param Query A query, e.g. one GetSavedQuery returns; its name is not used.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassEntityHandle> GetQueryEntities(UWorld* World, const FMassDebuggerQuery& Query) const;

	/**
	 * @param World A world with Mass entities.
	 * @param bIncludeEmpty Whether to list archetypes that have no entities.
	 * @return The world's Mass archetypes.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassArchetypeInfo> GetArchetypes(UWorld* World, bool bIncludeEmpty) const;

	/**
	 * @param World A world with Mass entities.
	 * @param ArchetypeName A name GetArchetypes lists, e.g. an entity config's name.
	 * @return The entities of every archetype with that name.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API TArray<FMassEntityHandle> GetArchetypeEntities(UWorld* World, FName ArchetypeName) const;

	/**
	 * @param World The world the entity is in.
	 * @param Entity An entity of the world.
	 * @return The archetype the entity belongs to, which lists its fragment and tag types.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API FMassArchetypeInfo GetEntityArchetype(UWorld* World, FMassEntityHandle Entity) const;

	/**
	 * @param World The world the entity is in.
	 * @param Entity An entity of the world.
	 * @param FragmentType A fragment (sparse ones included), shared fragment or const shared fragment struct the entity has.
	 * @return The fragment's values in the struct's text form, e.g. "(Radius=40.000000)", since Mass fragment structs are not exported to Python.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API FString GetEntityFragmentText(UWorld* World, FMassEntityHandle Entity, UScriptStruct* FragmentType) const;

	/**
	 * Whether a Mass agent component created its Mass entity or drives an existing one, which entity it is, and whether its actor is a
	 * Mass agent or a puppet. A component registers with Mass in a game world, e.g. the PIE world, and gets its entity on the next
	 * Mass frame.
	 * @param Component A Mass agent component, e.g. one of an actor in the PIE world.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Mass|Debugger")
	UE_API FMassAgentComponentInfo GetAgentComponentInfo(const UMassAgentComponent* Component) const;
};

#undef UE_API
