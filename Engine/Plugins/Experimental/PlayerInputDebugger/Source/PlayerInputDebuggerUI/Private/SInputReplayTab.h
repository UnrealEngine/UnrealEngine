// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "InputDebugUIExtensions.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class IInputDebugSession;
class ITableRow;
class SEditableTextBox;
class STableViewBase;
template <typename ItemType> class SListView;

/**
 * Tab that records and plays back platform input (PlayerInputDebuggerReplay) on
 * the attached instance. Commands and status flow through the session over the
 * message bus, so it works identically against the local editor process and a
 * remote cooked client. Paths span two domains: recording and playback names
 * resolve on the target machine's disk, while the local-upload playback path
 * and the record-to-this-machine stream use THIS machine's disk (see
 * bPlaybackFileIsLocalUpload and bRecordToThisMachine).
 */
class SInputReplayTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SInputReplayTab) {}
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SInputReplayTab() override;

	/** Switches the data source; null detaches. */
	void SetSession(TSharedPtr<IInputDebugSession> InSession);

private:
	TSharedRef<SWidget> MakeRecordingSection();
	TSharedRef<SWidget> MakePlaybackSection();
	TSharedRef<SWidget> MakeEventFeedSection();

	TSharedRef<ITableRow> OnGenerateFeedRow(TSharedPtr<FString> Item, const TSharedRef<STableViewBase>& OwnerTable);

	/** Right-click menu on the feed list (Copy / Copy All / Clear). */
	TSharedPtr<SWidget> OnFeedContextMenuOpening();

	/** Copies the selected feed line(s) to the clipboard. */
	void CopySelectedFeedLines();

	/** Copies the whole feed to the clipboard (for pasting an error log elsewhere). */
	void CopyAllFeedLines();

	/** Empties the session's feed ring buffer and this tab's mirror of it. */
	void ClearEventFeed();

	/** Active-timer poll: mirrors the session's feed ring buffer into the list view when its version changes. */
	EActiveTimerReturnType RefreshEventFeed(double InCurrentTime, float InDeltaTime);

	bool IsConnected() const;
	bool IsReplayAvailable() const;
	/** UE::PlayerInputDebugger::EReplayState of the latest status; Idle when detached or unavailable. */
	int32 GetReplayState() const;
	FText GetRecordingStatusText() const;
	FText GetStatusLineText() const;

	/** File picker over THIS machine's disk (starts in Saved/InputRecordings); fills the playback file box with the chosen path. */
	FReply OnBrowseForPlaybackFile();

	/** Opens this machine's Saved/InputRecordings in the OS file browser (UI-side twin of Input.Replay.OpenFolder). */
	FReply OnOpenRecordingsFolder();

	/**
	 * This machine's default recordings directory. Derived independently because
	 * the UI module cannot link the runtime replay module (absent from program
	 * builds). Mirrors only the ProjectPersistentDownloadDir/InputRecordings
	 * fallback of FInputReplayService::GetDefaultRecordingDirectory, NOT its
	 * Input.Replay.Directory override (unknowable from here), so the two diverge
	 * whenever that CVar is set on the target. Only meaningful for the
	 * local-process session; remote instances keep recordings on their own disk.
	 */
	static FString GetLocalRecordingsDirectory();

	FInputDebugUIExtensions Extensions;
	TSharedPtr<IInputDebugSession> Session;

	TSharedPtr<SEditableTextBox> RecordingFileInput;
	TSharedPtr<SEditableTextBox> PlaybackFileInput;

	/**
	 * True when the playback file box holds a path on THIS machine (chosen via
	 * the picker) that should be uploaded to the target on Play. Cleared when
	 * the user types a path, which is then treated as target-side.
	 */
	bool bPlaybackFileIsLocalUpload = false;

	/** Tab-owned mirror of the session's feed ring buffer, so the list view's items source survives session switches. */
	TArray<TSharedPtr<FString>> FeedItems;
	TSharedPtr<SListView<TSharedPtr<FString>>> FeedListView;
	uint32 LastSeenFeedVersion = 0;

	/** Sent with every start command: seconds to wait on the target before recording/playback begins. */
	float StartDelaySeconds = 0.0f;

	/** Sent with Start Recording: auto-stop after this many seconds (0 = manual stop). */
	float AutoStopDurationSeconds = 0.0f;

	/**
	 * When true, the target streams events back and THIS machine writes the file
	 * (works for any target, required for consoles whose disk is not writable).
	 * When false, the target writes to its own disk. Defaults on - the safe,
	 * always-works choice.
	 */
	bool bRecordToThisMachine = true;
};
