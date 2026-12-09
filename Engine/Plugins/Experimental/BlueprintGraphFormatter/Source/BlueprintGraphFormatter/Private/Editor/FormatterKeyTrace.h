// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Commands/InputChord.h"
#include "InputCoreTypes.h"

class FUICommandInfo;
class SWidget;

/**
 * Watches the Format Graph chord before Slate dispatches it. It formats on key release unless the held key
 * click-spawned a node, takes the key from a competing command in the same editor, and explains dead presses.
 */
class FFormatterKeyTrace : public IInputProcessor
{
public:
	/**
	 * OwnCommand's active chord is re-read on every key press, so user rebinds are honored.
	 * OnFormat runs the format directly; CanFormat says whether a focused graph can be formatted.
	 */
	FFormatterKeyTrace(TSharedPtr<const FUICommandInfo> InOwnCommand, FSimpleDelegate InOnFormat, TDelegate<bool()> InCanFormat)
		: OwnCommand(InOwnCommand), OnFormat(InOnFormat), CanFormat(InCanFormat) {}

	//~ IInputProcessor
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("BlueprintGraphFormatterKeyTrace"); }

	/**
	 * Called by the command when it fires. Returns true when the press came through this tracer, which already
	 * formats on key release unless a mouse click arrives first; a press typed into a text field also gets true and
	 * formats nothing. A menu or console invocation gets false.
	 */
	bool DeferToKeyRelease();

	/** Called by the module when a format runs, so the tracer knows the key arrived. */
	void NotifyCommandFired() { bCommandFired = true; }

	/** Logs every registered command whose active chord equals the given one, modifiers included. */
	static void LogCommandsUsingChord(const FInputChord& Chord);

private:
	/**
	 * True when the focused widget is the panel of a Blueprint graph the formatter can act on, not a text field inside it.
	 * When false, OutReason says why in the console command's wording.
	 */
	bool IsFocusInFormattableGraph(FSlateApplication& SlateApp, FString& OutFocusChain, FString& OutReason) const;
	/** Logs why a press of the chord was skipped. A repeat of the same reason is held back for a while so typing elsewhere stays quiet. */
	void LogSkippedPress(const FInputChord& Chord, const FString& Reason, const FString& FocusChain);
	/** Name of another command mapped on the focused editor that also uses the chord, or empty. */
	FString FindCompetingCommand(const FInputChord& Chord) const;

	TSharedPtr<const FUICommandInfo> OwnCommand;
	FSimpleDelegate OnFormat;
	TDelegate<bool()> CanFormat;
	TSet<FString> ReportedCompetitors;
	/** The full chord of the last watched press, so diagnostics look up the same binding that was matched. */
	FInputChord LastChord;
	FString LastFocusChain;
	/** A matching press just went through to the command list; cleared when the command reports back or next tick. */
	bool bArmed = false;
	/** The format waits for the key to come up. */
	bool bPendingFormat = false;
	bool bPendingCheck = false;
	bool bCommandFired = false;
	/** A press the focus check rejected. It is logged on the next tick, and only if no format ran in the meantime. */
	bool bPendingSkip = false;
	FString PendingSkipReason;
	FString PendingSkipChain;
	/** True from a swallowed press until its key up, so auto-repeats never reach the competing command either. */
	bool bSwallowingKey = false;
	bool bLoggedCompetitorList = false;
	/** A press that lands in a text field is typing: the command that Slate dispatches for it must not format. */
	bool bTypingPress = false;
	/** The last skipped press that was logged, and when, so identical skips are rate limited. */
	FString LastSkipKey;
	double LastSkipLogTime = 0.0;
};
