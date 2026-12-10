// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Scripting/GameplayDebuggerScriptingTypes.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/Object.h"
#include "GameplayDebuggerToolset.generated.h"

class AActor;
class APlayerController;
class UAsyncFunctionResultObject;
class UAsyncFunctionResultVoid;
class UGameplayDebuggerSubsystem;

/**
 * AI tools over UGameplayDebuggerSubsystem, which stays free of the toolset modules.
 * Every tool forwards to the subsystem of Player's world when Player is given, else of the first game or PIE world with a local player,
 * else of the first game or PIE world, else of the world the toolset host resolves.
 * Behavior, Player rules and errors are the subsystem's.
 * See its documentation.
 * With no qualifying world, IsAvailable is false, the other readers and SetActiveRow raise, and the async mutators return an error result.
 * The remembered-categories statics need no world.
 * The show-flag and editor-mode tools forward to UGameplayDebuggerEditorSubsystem and need no world either.
 */
UCLASS(MinimalAPI)
class UGameplayDebuggerToolset : public UObject, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/** The subsystem the tools run on: Player's world's when Player has a world, else the class doc's order; null when no world qualifies. */
	static GAMEPLAYDEBUGGEREDITOR_API UGameplayDebuggerSubsystem* ResolveSubsystem(const APlayerController* Player = nullptr);

	/** Whether the player has a Gameplay Debugger here; false where every other tool would raise or return an error result. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static GAMEPLAYDEBUGGEREDITOR_API bool IsAvailable(APlayerController* Player = nullptr);

	/** Turns the debugger on or off as the activation key does, and completes once the replicated on state matches bActive. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static GAMEPLAYDEBUGGEREDITOR_API UAsyncFunctionResultVoid* SetGameplayDebuggerActive(bool bActive, APlayerController* Player = nullptr);

	/**
	 * Whether the player's debugger is on locally, or in Simulate, where it is on from the start without the local flag, whether it is on.
	 * On a client this leads the server's confirmation.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static bool IsGameplayDebuggerActive(APlayerController* Player = nullptr);

	/** Selects the actor to inspect (null clears), and completes once the replicated selection is DebugActor. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static UAsyncFunctionResultVoid* SetDebugActor(AActor* DebugActor = nullptr, APlayerController* Player = nullptr);

	/** Selects the actor of this world named ActorName (its object name); error result when none or several match. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static UAsyncFunctionResultVoid* SetDebugActorByName(FName ActorName, APlayerController* Player = nullptr);

	/**
	 * Selects the pawn closest to the player's view direction, as holding the activation key does.
	 * The value is the picked pawn.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static UAsyncFunctionResultObject* PickDebugActor(APlayerController* Player = nullptr);

	/** The inspected actor, null when none is selected or it is not relevant on this client. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static AActor* GetDebugActor(APlayerController* Player = nullptr);

	/** The whole debugger state in one read: on states, debug actor, active row, rows, view point. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static GAMEPLAYDEBUGGEREDITOR_API FGameplayDebuggerState GetState(APlayerController* Player = nullptr);

	/** Categories in HUD order with slot, row, toggle state and key bindings. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static GAMEPLAYDEBUGGEREDITOR_API TArray<FGameplayDebuggerCategoryState> GetCategories(APlayerController* Player = nullptr);

	/** Extensions with their names, on state, described state and key bindings. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static TArray<FGameplayDebuggerExtensionDescription> GetExtensions(APlayerController* Player = nullptr);

	/**
	 * Enables or disables one category.
	 * bRemember also edits the user's remembered categories, as the HUD slot key does.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static UAsyncFunctionResultVoid* SetCategoryEnabled(FName Category, bool bEnabled, bool bRemember = false
		, APlayerController* Player = nullptr);

	/**
	 * What the HUD shows for enabled categories.
	 * Empty Categories means every enabled one, and bStripMarkup removes {color} tags.
	 * Runs the collect of client-collecting categories first, including any input a previous call left pending there (e.g. a Mass pick).
	 * That collect also runs a category's own collect-time picking (e.g. the Mass category's, when it has no debug actor and debug entities are set).
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static TArray<FGameplayDebuggerCategorySnapshot> GetCategorySnapshots(const TArray<FName>& Categories
		, bool bStripMarkup, APlayerController* Player = nullptr);

	/** Shows the given row of category slots on the HUD, 0 to NumRows - 1 of GetState, and raises out of range. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static GAMEPLAYDEBUGGEREDITOR_API void SetActiveRow(int32 RowIndex, APlayerController* Player = nullptr);

	/** Runs one of a category's key-bound actions by handler name, as GetCategories lists them, and completes once its effect arrived. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static UAsyncFunctionResultVoid* SendCategoryInput(FName Category, FName HandlerName
		, APlayerController* Player = nullptr);

	/** Runs one of an extension's key-bound actions by handler name (GameHUD: ToggleHUD, ToggleMessages; Spectator: Toggle). */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static GAMEPLAYDEBUGGEREDITOR_API UAsyncFunctionResultVoid* SendExtensionInput(FName ExtensionName, FName HandlerName
		, APlayerController* Player = nullptr);

	/** The categories the user's settings turn on at activation, sorted, or empty for the categories' own defaults. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static GAMEPLAYDEBUGGEREDITOR_API TArray<FName> GetRememberedCategories();

	/**
	 * Replaces the remembered categories and saves the settings.
	 * An empty set restores the categories' own defaults.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static void SetRememberedCategories(const TArray<FName>& CategoryNames);

	/** Whether any level viewport has the AI Debug show flag on, which the HUD needs in Simulate and in the editor world. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static bool IsAIDebugShowFlagEnabled();

	/**
	 * Sets or clears the AI Debug show flag on every level viewport; in Simulate and in the editor world the HUD draws only where it is on.
	 * The editor world also needs SetGameplayDebuggerActive, and Simulate, which starts active, needs it again after a deactivation.
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Write"))
	static void SetAIDebugShowFlagEnabled(bool bEnabled);

	/** Whether the Gameplay Debugger editor mode is active; it follows the HUD at the next viewport draw or tick. */
	UFUNCTION(Category = "GameplayDebugger", meta = (AICallable, AIAccessMode = "Read"))
	static bool IsEditorModeActive();
};
