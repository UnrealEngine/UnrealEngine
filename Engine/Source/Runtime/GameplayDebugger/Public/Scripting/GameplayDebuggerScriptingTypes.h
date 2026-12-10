// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineTypes.h"
#include "GameplayDebuggerTypes.h"
#include "UObject/ObjectPtr.h"
#include "GameplayDebuggerScriptingTypes.generated.h"

class AActor;

/**
 * One key binding of a category or extension, addressable by Name.
 * A repeated key-derived name addresses the first handler bound with it.
 */
USTRUCT()
struct FGameplayDebuggerInputHandlerDescription
{
	GENERATED_BODY()

	/** Position in the addon's handler list. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Index = INDEX_NONE;

	/**
	 * The name script addresses the handler by: the HandlerName it was bound with, else its config name, else its key description with modifiers.
	 * An explicit name already bound on the addon is dropped for the key-derived name.
	 * A repeated key-derived name addresses the first handler bound with it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	UPROPERTY(meta = (PythonReadOnly))
	FName KeyName;

	UPROPERTY(meta = (PythonReadOnly))
	bool bShift = false;

	UPROPERTY(meta = (PythonReadOnly))
	bool bCtrl = false;

	UPROPERTY(meta = (PythonReadOnly))
	bool bAlt = false;

	UPROPERTY(meta = (PythonReadOnly))
	bool bCmd = false;

	/**
	 * Local runs where the key is pressed.
	 * Replicated runs on the authority.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	EGameplayDebuggerInputMode Mode = EGameplayDebuggerInputMode::Local;

	/** The key with its modifiers as the HUD prints it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString KeyDescription;
};

/** A Gameplay Debugger category of a player's debugger: where it sits on the HUD, whether it is on, and its key bindings. */
USTRUCT()
struct FGameplayDebuggerCategoryState
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = false;

	/** Position in the replicator's category list for this session; not stable across sessions. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 CategoryId = INDEX_NONE;

	/**
	 * The HUD slot the category's key toggles.
	 * Two categories can share one.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int32 SlotIndex = INDEX_NONE;

	/** The HUD row the slot is on. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 RowIndex = INDEX_NONE;

	/** The slot's label, "A+B" for a shared slot. */
	UPROPERTY(meta = (PythonReadOnly))
	FString SlotName;

	/** The category draws on this machine. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsLocal = false;

	/** The category collects its data on this machine. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasAuthority = false;

	/** The HUD hides the category while no debug actor is selected. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bShowOnlyWithDebugActor = false;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerInputHandlerDescription> InputHandlers;
};

/** One of a category's replicated data packs and how far it has come. */
USTRUCT()
struct FGameplayDebuggerDataPackInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	int32 Index = INDEX_NONE;

	/**
	 * Bumped on every new collection the server sent.
	 * Compare two reads of the same pack for change.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int32 DataVersion = 0;

	/** The debug actor change the pack was collected for; equal to the state's DebugActorSyncCounter when current. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 SyncCounter = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 DataSize = 0;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsReplicating = false;

	/** Fraction of the pack received, 1 when complete. */
	UPROPERTY(meta = (PythonReadOnly))
	float Progress = 0.f;
};

/** What one Gameplay Debugger category shows on a player's HUD. */
USTRUCT()
struct FGameplayDebuggerCategorySnapshot
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Category;

	/**
	 * HUD text in print order, one entry per line.
	 * Keeps {color} markup unless stripped: red marks failures, yellow values, green active state.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Lines;

	/**
	 * World-space shapes the category draws.
	 * ShapeData packing depends on Type (e.g. Point = [Location, (Radius, 0, 0)]).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerShape> Shapes;

	// @todo have the server echo a client request serial with the debug actor, as category inputs are acked
	// the wait would then end on the matching change instead of the next one

	/**
	 * True while the snapshot may still show a previous debug actor or session.
	 * The cause is a client's actor change or activation not back from the server, or a data pack still replicating or collected for another actor.
	 * On a client, text and shapes of categories without data packs carry no actor stamp.
	 * They can lag behind this flag by one replication, plus the category's collection interval when it has one.
	 * Client actor changes are matched to the server's echo heuristically.
	 * Overlapping requests mixed with the user's own selection can end the wait one change early or hold it until the next change.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bDataPending = false;

	/**
	 * False when the HUD hides the category because it needs a debug actor and none is selected.
	 * Lines and Shapes are empty then.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bDrawnOnHud = false;

	/** The category's readable state by name, as it describes itself; empty for a category that describes nothing. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerStateValue> State;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerDataPackInfo> DataPacks;
};

/** A Gameplay Debugger extension of a player's debugger and its state. */
USTRUCT()
struct FGameplayDebuggerExtensionDescription
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/** The extension's feature is on; false for one that has no on state. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bActive = false;

	/** The header row text, with {color} markup; empty when the extension's key is unbound. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerStateValue> State;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayDebuggerInputHandlerDescription> InputHandlers;
};

/** The state of a player's Gameplay Debugger in one read. */
USTRUCT()
struct FGameplayDebuggerState
{
	GENERATED_BODY()

	/**
	 * The replicated on state.
	 * On a client it follows the server.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsEnabled = false;

	/**
	 * The local on state, which a client's toggle sets before the server confirms.
	 * In Simulate the debugger is on from the start, without the local flag: false here beside bIsEnabled until something toggles.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsLocallyEnabled = false;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsEditorWorld = false;

	/** Null when none is selected or it is not relevant on this client. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<AActor> DebugActor;

	/** The selected actor's name as replicated, set even when DebugActor is not relevant here. */
	UPROPERTY(meta = (PythonReadOnly))
	FName DebugActorName;

	UPROPERTY(meta = (PythonReadOnly))
	TEnumAsByte<ENetRole> DebugActorRole = ROLE_None;

	/** Bumped on every debug actor change the server applied. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 DebugActorSyncCounter = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 ActiveRowIndex = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumRows = 0;

	/**
	 * A view other than the player camera is set (ejected PIE, editor camera).
	 * ViewLocation and ViewDirection hold it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasDetachedViewPoint = false;

	UPROPERTY(meta = (PythonReadOnly))
	FVector ViewLocation = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector ViewDirection = FVector::ForwardVector;
};
