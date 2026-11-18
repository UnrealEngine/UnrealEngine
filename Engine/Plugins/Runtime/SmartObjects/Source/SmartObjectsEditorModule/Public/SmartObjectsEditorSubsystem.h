// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "SmartObjectsEditorSubsystem.generated.h"

#define UE_API SMARTOBJECTSEDITORMODULE_API

class UWorld;

/** Editor operations on Smart Objects for scripts. */
UCLASS(MinimalAPI)
class USmartObjectsEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Builds the Smart Object collections of a World Partition world, as Build > Build Smart Object Collections does: an external
	 * commandlet loads every cell, stores the Smart Object components in the world's persistent collections and saves them (through
	 * source control), then the map is reloaded. Blocks until the build finishes. Only components with bCanBePartOfCollection set
	 * are collected, and a definition that fails validation keeps its components out.
	 * World must be the map open in the editor, saved at least once, with no play session running and no unsaved map changes.
	 * For a level without World Partition, use ASmartObjectPersistentCollection.RebuildCollection on its collection actor.
	 */
	UFUNCTION(Category = "Smart Objects", meta = (PythonCallable, ScriptName = "BuildWorldPartitionCollections"))
	UE_API void BuildWorldPartitionCollections(UWorld* World) const;
};

#undef UE_API
