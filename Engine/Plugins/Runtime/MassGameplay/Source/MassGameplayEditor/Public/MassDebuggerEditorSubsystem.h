// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Mass/EntityHandle.h"
#include "UObject/ObjectPtr.h"

#include "MassDebuggerEditorSubsystem.generated.h"

#define UE_API MASSGAMEPLAYEDITOR_API

class UClass;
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
};

#undef UE_API
