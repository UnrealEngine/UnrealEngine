// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "UObject/ObjectMacros.h"
#include "Engine/Console.h"

#include "EnhancedConsole.generated.h"

class UCanvas;
struct FAutoCompleteCommand;

/* Layout and placeholder color supplied by the game for Enhanced Console. */
struct FConsoleStyleOverrides
{
	/* Multiplier applied to the console text size. */
	float TextScale = 1.0f;

	/* Spacing on each side of the command/description divider, in canvas units. */
	float DescriptionPadding = 0.0f;

	/* Fraction of console width reserved for current variable values. */
	float ValueColumnWidthFraction = 0.0f;

	/* Color of unfilled argument slots and ghost completion text. */
	FColor PlaceholderColor = FColor::White;
};

/**
 * Console with assisted input: argument slots, ghost completion, execution targets and variable value readback.
 * Games subclass this rather than UConsole when they want the richer input line.
 */
UCLASS(Within = GameViewportClient, config = Input, transient, MinimalAPI)
class UEnhancedConsole : public UConsole
{
	GENERATED_UCLASS_BODY()

public:

	/* Returns whether the assisted input path is active; subclasses may gate this behind their own setting. */
	ENGINE_API virtual bool IsEnhancedConsoleEnabled() const;

	/* Resets assisted input state and restores a hidden execution prefix when returning to legacy mode. */
	ENGINE_API virtual void OnEnhancedConsoleChanged();

	/* Returns the game-defined layout and placeholder color. */
	ENGINE_API virtual FConsoleStyleOverrides GetConsoleStyleOverrides() const;

	/* Returns the text used for both the ghost preview and accepted Tab completion. */
	ENGINE_API virtual FString BuildAutoCompleteInput(const FAutoCompleteCommand& Command, const FString& Input) const;

	/* Returns the input text to pass to autocomplete search; games may strip their execution prefixes. */
	ENGINE_API virtual FString GetAutoCompleteSearchText(const FString& Input) const;

	/* Checks or rewrites a command before execution; false displays Error and keeps the input and console open. */
	ENGINE_API virtual bool PrepareConsoleCommand(FString& Command, FString& Error);

	/* Game hook for refreshing value readbacks while the console is open. */
	ENGINE_API virtual void RefreshConsoleVariableValues();

	/* Game hook for adding display information to recalled command entries. */
	ENGINE_API virtual void AugmentAutoCompleteHistory(TArray<FAutoCompleteCommand>& List);

	/* Returns cached current/default values and availability for a command; false means no cached result. */
	ENGINE_API virtual bool GetCachedConsoleVariableValue(const FString& Command, FString& Value, FString& DefaultValue, bool& bAvailable) const;

	/* Clears autocomplete/assisted-input state back to defaults. */
	ENGINE_API void ResetConsole();

	// UConsole interface
	ENGINE_API virtual void BuildRuntimeAutoCompleteList(bool bForce = false) override;
	ENGINE_API virtual void UpdateCompleteIndices(bool bIsSearchNarrowing = false) override;
	ENGINE_API virtual void SetInputText(const FString& Text) override;
	ENGINE_API virtual void ConsoleCommand(const FString& Command) override;
	ENGINE_API virtual void AppendInputText(const FString& Text) override;
	ENGINE_API virtual void PostRender_Console(UCanvas* Canvas) override;

protected:

	ENGINE_API virtual bool InputKey_InputLine(FInputDeviceId DeviceId, FKey Key, EInputEvent Event, float AmountDepressed = 1.f, bool bGamepad = false) override;
	ENGINE_API virtual void PostRender_InputLine(UCanvas* Canvas, FIntPoint UserInputLinePos) override;
	ENGINE_API virtual void SetAutoCompleteFromHistory() override;
	ENGINE_API virtual void SetInputLineFromAutoComplete() override;
	ENGINE_API virtual void UpdatePrecompletedInputLine() override;

	/* Execution prefix stored separately from the input text, such as Cheat for the server destination. */
	FString InputExecutionPrefix;

	/* Validation error drawn above the console after a command is rejected. */
	FString CommandInputError;

	/* First character of the selected argument slot, or INDEX_NONE when no slot is selected. */
	int32 AutoCompleteParameterSelectionStart = INDEX_NONE;

	/* Character immediately after the selected argument slot, or INDEX_NONE when no slot is selected. */
	int32 AutoCompleteParameterSelectionEnd = INDEX_NONE;

	/* Argument-slot strings inserted by the last accepted completion, used when deleting generated text. */
	TArray<FString> GeneratedAutoCompleteParameterHints;

	/* Suppresses the ghost completion after deletion until typing or Tab resumes. */
	bool bSuppressAutoCompletePreview = false;

private:

	/* False when appending characters can still widen the result set, which makes the empty-result early out unsafe. */
	bool CanEarlyOutOnSearchNarrowing() const;

	/* Populates AutoComplete with argument suggestions for an already resolved command; true when it has taken over. */
	bool TryPopulateArgumentSuggestions();

	/* Orders the gathered matches for display. */
	void SortAutoComplete();

	/* The base console ordering, used when the assisted path is switched off. */
	void SortAutoCompleteLegacy();

	/* Selects the next argument slot, or the previous slot when bReverse is true. */
	bool SelectAutoCompleteParameter(bool bReverse = false);

	/* Removes the selected argument slot so incoming text can replace it. */
	bool RemoveSelectedAutoCompleteParameter();

	/* Removes generated slots and reports whether the cursor was inside one of them. */
	bool RemoveGeneratedAutoCompleteParameters(bool& bCursorWasInParameter);

	/* Selects the other client/server entry for the same command while preserving entered arguments. */
	bool CycleConsoleTarget();
};
