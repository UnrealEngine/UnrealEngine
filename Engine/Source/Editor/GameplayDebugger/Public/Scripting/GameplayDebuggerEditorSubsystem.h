// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorSubsystem.h"
#include "GameplayDebuggerEditorSubsystem.generated.h"

class SLevelViewport;

/**
 * Drives the editor side of the Gameplay Debugger as a user does:
 * the "AI Debug" show flag of the level viewports, and the editor mode that follows it.
 * In Simulate and in the editor world the debugger draws its HUD on the level viewports, only where that flag is on.
 * Everything else (activation, actor, categories) is on UGameplayDebuggerSubsystem of the world being debugged.
 * AI tools reach it through UGameplayDebuggerToolset.
 */
UCLASS(MinimalAPI)
class UGameplayDebuggerEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** @return whether any level viewport of the level editor has the AI Debug show flag on; false without a level editor (commandlet) */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGEREDITOR_API bool IsAIDebugShowFlagEnabled() const;

	/**
	 * Sets or clears the AI Debug show flag on every level viewport of the level editor and redraws them, as the viewport Show menu does for one.
	 * In Simulate and in the editor world the Gameplay Debugger draws its HUD only where this flag is on;
	 * the editor world also needs SetGameplayDebuggerActive, and Simulate, which starts active, needs it again after a deactivation.
	 * The flag is the viewport's own: it also shows other AI debug drawing and persists with the viewport's settings.
	 * A viewport in Game View gets the flag in its game show flags, which it drops when it leaves Game View.
	 * Raises when there is no level viewport: no level editor, or every viewport tab closed.
	 * @param bEnabled whether the level viewports should draw the AI Debug channel
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGEREDITOR_API void SetAIDebugShowFlagEnabled(bool bEnabled);

	/**
	 * Whether the Gameplay Debugger editor mode is active: its toolkit panel is open.
	 * The mode follows the HUD: it turns on at the next viewport draw that shows the HUD and off at the next viewport tick with the flag cleared.
	 * It reads false once the mode is queued to leave; the mode's exit runs at the following tick.
	 * @return whether the mode is active; false without a level editor (commandlet, or before the level editor starts)
	 */
	UFUNCTION(Category = "GameplayDebugger", meta = (PythonCallable))
	GAMEPLAYDEBUGGEREDITOR_API bool IsEditorModeActive() const;

	/** @return the level editor's open viewports, which the show-flag functions walk; empty without a level editor (commandlet) */
	static GAMEPLAYDEBUGGEREDITOR_API TArray<TSharedPtr<SLevelViewport>> GetLevelViewports();
};
