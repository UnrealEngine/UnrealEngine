// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultObject.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Containers/Ticker.h"
#include "GameplayDebuggerTypes.h"
#include "Scripting/GameplayDebuggerScriptingTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "GameplayDebuggerSubsystem.generated.h"

class AActor;
class AGameplayDebuggerCategoryReplicator;
class APlayerController;

/**
 * Drives the Gameplay Debugger of this world's players as a user does: activate it, pick the debug actor, toggle categories, read what the HUD shows.
 * Player null means the first local player.
 * Given, it must be a local player of this world.
 * The editor world has one debugger when "Enable Gameplay Debugger In Editor" was on as the map loaded.
 * A dedicated server has none.
 * Changes that can cross the wire return an async result.
 * It completes in the call where this machine has authority, and is pending on a client until the server's reply replicates back.
 * Readers raise where a change would return an error result.
 * AI tools reach it through UGameplayDebuggerToolset in the GameplayDebuggerEditor module.
 */
UCLASS(NotBlueprintType, MinimalAPI)
class UGameplayDebuggerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Whether a debugger exists for the player here; false where every other function would raise or return an error result. */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API bool IsAvailable(APlayerController* Player = nullptr) const;

	/**
	 * Turns the debugger on or off as the activation key does.
	 * Turning it on selects the actor under the view, else the local player.
	 * In Simulate the debugger is on from the start, without the local flag.
	 * @param bActive whether the debugger should be on
	 * @return completes once the replicated on state matches bActive;
	 * an error result while a previous toggle is still unconfirmed or the user holds the activation key
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SetGameplayDebuggerActive(bool bActive, APlayerController* Player = nullptr);

	/**
	 * On a client the local on state leads the server's confirmation.
	 * In Simulate the debugger is on from the start, without the local flag.
	 * @return whether the player's debugger is on locally, or in Simulate whether the replicated on state is on
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API bool IsGameplayDebuggerActive(APlayerController* Player = nullptr) const;

	/**
	 * Selects the actor the debugger inspects.
	 * On a client the selection reaches the server like the user's own.
	 * @param DebugActor actor in this world, replicated or level-placed when called on a client, or null to clear the selection
	 * @return completes once the replicated selection is DebugActor;
	 * an error result when a later selection supersedes it, the actor is destroyed first, or the actor cannot be selected
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SetDebugActor(AActor* DebugActor, APlayerController* Player = nullptr);

	/**
	 * Selects the actor of this world named ActorName, as SetDebugActor would.
	 * @param ActorName the actor's object name (GetFName), as GetState reports it in DebugActorName
	 * @return SetDebugActor's result; an error result when no actor or more than one actor has that name
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SetDebugActorByName(FName ActorName, APlayerController* Player = nullptr);

	/**
	 * Selects the pawn closest to the player's view direction, as one pass of holding the activation key does.
	 * On authority with the editor present, the pick also becomes the editor's actor selection, as the key does.
	 * @return the picked pawn, once the replicated selection is it; an error result, with the selection unchanged, when no pawn is in view,
	 * the pawn in view exists only on this client, the previous selection is still unconfirmed, or the debugger has no player (the editor world's)
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultObject* PickDebugActor(APlayerController* Player = nullptr);

	/** @return the inspected actor, null when none is selected or it is not relevant on this client */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API AActor* GetDebugActor(APlayerController* Player = nullptr) const;

	/**
	 * The whole state in one read.
	 * The debug actor repeats GetDebugActor.
	 * bIsLocallyEnabled repeats IsGameplayDebuggerActive, except in Simulate, where bIsEnabled does.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API FGameplayDebuggerState GetState(APlayerController* Player = nullptr) const;

	/**
	 * On a client a toggle shows once the server applied it.
	 * @return categories in HUD order with their slot, row, toggle state and key bindings
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API TArray<FGameplayDebuggerCategoryState> GetCategories(APlayerController* Player = nullptr) const;

	/** @return the debugger's extensions with their names, on state, described state and key bindings */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API TArray<FGameplayDebuggerExtensionDescription> GetExtensions(APlayerController* Player = nullptr) const;

	/**
	 * Enables or disables one category for this session.
	 * Unlike the HUD slot key, other categories sharing its slot are unaffected.
	 * @param Category exact category name, as GetCategories lists it
	 * @param bEnabled whether the category should be on
	 * @param bRemember also add or remove the category in the user's remembered categories, as the HUD slot key does
	 * @return completes once the replicated toggle matches bEnabled; on a client an error result while the debugger is off there,
	 * while a previous change to the same category is unconfirmed, and when the debugger is turned off before the server confirms
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SetCategoryEnabled(FName Category, bool bEnabled, bool bRemember = false
		, APlayerController* Player = nullptr);

	/**
	 * Captures what the HUD shows for enabled categories, without needing the HUD to render.
	 * A category the HUD hides for lack of a debug actor comes back with bDrawnOnHud false and no lines or shapes.
	 * A drawn category that collects on the client runs its CollectData first, as the HUD draw does, with whatever that collect does
	 * (e.g. carrying out a pending Mass entity pick and sending its server RPCs).
	 * @param Categories names of enabled categories, or empty for every enabled category
	 * @param bStripMarkup remove {color} tags from Lines
	 * @return one snapshot per selected category, in HUD order for an empty list and in the given order otherwise
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API TArray<FGameplayDebuggerCategorySnapshot> GetCategorySnapshots(const TArray<FName>& Categories, bool bStripMarkup
		, APlayerController* Player = nullptr);

	/**
	 * Shows the given row of category slots on the HUD, as the row keys do.
	 * It acts locally and nothing crosses the wire.
	 * Raises when RowIndex is out of range.
	 * @param RowIndex 0 to GetState's NumRows - 1
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API void SetActiveRow(int32 RowIndex, APlayerController* Player = nullptr);

	/**
	 * Runs one of a category's key-bound actions by name, as pressing its key does.
	 * A Local handler, or any handler where this machine has authority, runs in the call.
	 * On authority every enabled category then collects at once, as after any other change made here.
	 * A Replicated handler on a client runs on the server, which collects the category and answers.
	 * @param Category exact category name, as GetCategories lists it
	 * @param HandlerName the handler's Name, as GetCategories lists it under InputHandlers
	 * @return completes once the handler's effect has reached this machine's data packs;
	 * an error result while the debugger is off, for an unknown category or handler (listing the known names), a disabled category,
	 * a previous input to this debugger still unanswered, or a server that does not know the handler
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SendCategoryInput(FName Category, FName HandlerName, APlayerController* Player = nullptr);

	/**
	 * Runs one of an extension's key-bound actions by name, as pressing its key does.
	 * GameHUD's are ToggleHUD and ToggleMessages, Spectator's is Toggle.
	 * @param ExtensionName exact extension name, as GetExtensions lists it
	 * @param HandlerName the handler's Name, as GetExtensions lists it under InputHandlers
	 * @return complete once sent, as the engine's extensions act locally;
	 * an error result while the debugger is off, in Simulate (extensions are off there), for the editor world's debugger (no player to act on),
	 * or for an unknown extension or handler (listing the names)
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGER_API UAsyncFunctionResultVoid* SendExtensionInput(FName ExtensionName, FName HandlerName, APlayerController* Player = nullptr);

	/** The categories the user's settings turn on at activation, sorted by name; empty means the categories' own defaults. */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	static GAMEPLAYDEBUGGER_API TArray<FName> GetRememberedCategories();

	/**
	 * Replaces the categories the user's settings turn on at activation and saves the settings.
	 * The change takes effect at the next activation.
	 * @param CategoryNames the new set, or empty to restore the categories' own defaults
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	static GAMEPLAYDEBUGGER_API void SetRememberedCategories(const TArray<FName>& CategoryNames);

	//~ Begin USubsystem
	virtual void Deinitialize() override;
	//~ End USubsystem

private:
#if WITH_GAMEPLAY_DEBUGGER_MENU
	/** A change sent to the server and not yet seen replicated back. */
	struct FPendingRequest
	{
		enum class EKind : uint8
		{
			Activation,
			Category,
			DebugActor,
			CategoryInput
		};

		EKind Kind = EKind::Activation;
		TWeakObjectPtr<AGameplayDebuggerCategoryReplicator> Replicator;
		/** Activation and Category: the on state waited for */
		bool bTargetEnabled = false;
		/** Category and CategoryInput: the category, re-found by name on every poll */
		FName Category;
		/** Category: whether to remember it once confirmed */
		bool bRemember = false;
		/** DebugActor: the actor waited for (null when clearing), and the replicated sync counter when the request was sent */
		TWeakObjectPtr<AActor> Actor;
		bool bActorIsNull = false;
		int16 BaseCounter = 0;
		/** CategoryInput: the handler, the serial the server's ack carries, and once acked the pack versions waited for */
		FName Handler;
		uint16 InputSerial = UE::GameplayDebugger::UnsetInputSerial;
		bool bAcked = false;
		TArray<int16> AckedPackVersions;
		/** UAsyncFunctionResultVoid, or UAsyncFunctionResultObject completed with Actor for a pick */
		TStrongObjectPtr<UAsyncFunctionResult> Result;

		bool IsFor(EKind InKind, const AGameplayDebuggerCategoryReplicator& InReplicator) const;
	};

	/**
	 * Adds a request of Kind for Replicator and starts the per-frame poll.
	 * Result stays pending until a poll completes or fails it.
	 * The returned request is valid only until PendingRequests next changes.
	 * Never hold it across signaling a result, whose listener may call back in.
	 * @return The new request, for the caller to fill in its kind's fields.
	 */
	FPendingRequest& AddPendingRequest(FPendingRequest::EKind Kind, AGameplayDebuggerCategoryReplicator& Replicator, UAsyncFunctionResult& Result);
	/**
	 * Settles every request whose replicated state arrived.
	 * Results are signaled only after the list is updated, since a listener may call back in.
	 */
	bool PollPendingRequests(float DeltaTime);
	/** Fails every pending request with Reason. */
	void FailPendingRequests(const FString& Reason);
	/** Whether a request of Kind (and, for Category, of that category) is still waiting on Replicator. */
	bool HasPendingRequest(const AGameplayDebuggerCategoryReplicator& Replicator, FPendingRequest::EKind Kind, FName Category = NAME_None) const;
	/** Whether any actor change for Replicator is still pending. */
	bool HasPendingActorRequest(const AGameplayDebuggerCategoryReplicator& Replicator) const;

	TArray<FPendingRequest> PendingRequests;
	FTSTicker::FDelegateHandle PollHandle;
	/** Serial of the next name-keyed category input, which the server echoes in its ack */
	uint16 NextInputSerial = UE::GameplayDebugger::UnsetInputSerial + 1;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
};
