// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SPlayCheckInputDeck.h"
#include "UObject/WeakObjectPtr.h"

class SBox;
class SWidget;
class UGameViewportClient;
class UWorld;
struct FPlayCheckLiveInputDisplayDemand;
struct FPlayCheckPlayer;
struct FPlayCheckPlayerInputRecord;

// What a player's live Deck shows right now, as FPlayCheckInputDisplay::FindShownDeck gives it.
struct FPlayCheckShownDeck
{
	// Valid until the display's next Tick.
	TConstArrayView<FPlayCheckDeckControl> Controls;
	FPlayCheckDeckSettings Settings;
	FPlayCheckDeckViewState ViewState;
};

// PlayCheck's live input display: while PlayCheck drives a player, that player's own window shows the Deck
// (SPlayCheckInputDeck) with every input the player can trigger. One overlay per driven player, added to that player's
// own viewport client and registered with FPlayCheckOverlayRegistry, so a saved show-UI frame leaves it out. A show-UI
// Realtime capture records the presented backbuffer with the overlay in it; a render-target Realtime
// capture composites the same Deck into its frames from FindShownDeck. Its visibility is set once and never bound, and
// nothing is drawn through the HUD canvas or the debug-draw service.
//
// Shown while a drive runs on the player (or one recorded input on it since the last tick) and capture.InputDisplay is
// non-zero, or while a capture with input_burn_in films the player, when it lists only the inputs that capture has used so
// far; never for a player with no viewport or a Headless one. Once no drive runs, the overlay stays until the last change's after-effect has played out and no Realtime
// capture films the player, then for capture.InputDisplay.HoldSeconds, and fades out over capture.InputDisplay.FadeSeconds,
// so a short drive does not flash it on and off; a new input makes it opaque again at once. Owned and ticked by
// FPlayCheckModule, after the drive manager; a Realtime capture also ticks it as it begins, before its recorders start.
class FPlayCheckInputDisplay
{
public:
	FPlayCheckInputDisplay();
	~FPlayCheckInputDisplay();

	FPlayCheckInputDisplay(const FPlayCheckInputDisplay&) = delete;
	FPlayCheckInputDisplay& operator=(const FPlayCheckInputDisplay&) = delete;

	void Tick();

	// The first engine frame sure to present PlayerNumber's overlay fully opaque: InputDisplayRecordedFrameLag past the frame
	// it was shown on or its fade was last cut short. Unset while no overlay is up or it is fading. A Realtime capture
	// beginning skips the presents before it, so its clip opens on the Deck rather than gaining it a few frames in.
	TOptional<uint64> FindFirstOpaqueFrame(int32 PlayerNumber) const;

	// What PlayerNumber's Deck shows: its controls, settings and view state. Unset when the player has no overlay or its
	// overlay has no control to show.
	TOptional<FPlayCheckShownDeck> FindShownDeck(int32 PlayerNumber) const;

	// Removes the overlay of every player in World.
	void OnWorldBeginTearDown(const UWorld& World);

	// Removes every overlay, for module shutdown.
	void Reset();

private:
	struct FDisplayedInput;
	struct FLastEvent;
	struct FPlayerDisplay;
	struct FRecordedInputView;

	// Adds the overlay for a driven player and polls its mapped actions.
	FPlayerDisplay& Show(const FPlayCheckPlayer& Player);
	void Hide(int32 PlayerNumber, const TCHAR* Reason);

	// Logs once per player and reason why its display is not shown.
	void NoteNotShown(int32 PlayerNumber, const FString& Reason);

	// Merges the player's drivable inputs (when bPollActions) and, when the record has gained a drive or an entry since the
	// last merge, every record entry into the displayed inputs, appending a newly seen input at the end of its group. A
	// driven key that reaches an action is folded into that action's control rather than appended. While Demand's run films
	// the player with input_burn_in the list starts empty and gains only the record entries that run has used, with no poll.
	// True when the list changed.
	bool RefreshInputs(FPlayerDisplay& Display, const FPlayCheckPlayer* Player, bool bPollActions, const FPlayCheckPlayerInputRecord* Record,
		const FPlayCheckLiveInputDisplayDemand& Demand);

	// Rebuilds the Deck's content when its inputs changed (bInputsChanged), or the look settings or the viewport size did,
	// and re-applies the anchor when the settings did.
	void UpdateContent(FPlayerDisplay& Display, const FPlayCheckDeckSettings& Settings, bool bInputsChanged);

	// The Deck's view state from the player's record, now, and when the latest change's after-effect ends.
	void UpdateViewState(FPlayerDisplay& Display, const FPlayCheckPlayerInputRecord* Record, const FPlayCheckLiveInputDisplayDemand& Demand,
		double NowSeconds);

	TMap<int32, TUniquePtr<FPlayerDisplay>> Displays;
	TMap<int32, FString> NotShownReasons;

	// Each recorded player's record revision as the last tick saw it.
	TMap<int32, uint32> SeenRecordRevisions;
};

namespace UE::PlayCheck
{
	// capture.InputDisplay.AfterEffectFrames, clamped to 0..30: the after-effect's length live and burned in.
	int32 GetInputAfterEffectFrames();

	// Frames between the display taking a state and a recorded present that shows it. A state set on engine frame N is drawn
	// by frame N's Slate paint, or by N+1's when it was set after that paint (PlayCheck ticks after it), and the recorder
	// publishes its fed-frame count from the render thread, which presents behind the game thread. A live strike is held
	// this many recorded frames past its first, and a recorder starting as the display is first shown, or made
	// opaque again mid-fade, keeps no present of an engine frame before N plus this, one frame of margin past the first
	// that is sure to hold the opaque Deck.
	inline constexpr int32 InputDisplayRecordedFrameLag = 2;
}
