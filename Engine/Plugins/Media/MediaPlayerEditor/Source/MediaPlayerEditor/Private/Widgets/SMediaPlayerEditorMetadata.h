// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "MediaSampleQueue.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FReply;
struct FPropertyChangedEvent;
class ITableRow;
class STableViewBase;
class UMediaPlayer;
template <typename ItemType> class SListView;

namespace UE::MediaPlayerEditor::Private
{
	struct FMetadataEntry;
}

/**
 * Lists the metadata samples received by a media player, oldest first, and shows the payload of the selected one.
 *
 * Only samples received while this widget exists are listed: the media player only fetches metadata while a sink such
 * as this one is registered, so nothing is spent on metadata while no tab shows it.
 */
class SMediaPlayerEditorMetadata
	: public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SMediaPlayerEditorMetadata)
		: _bNameMediaSource(true)
		{ }

		/** Whether hints name the media source, which is redundant where the media source is the asset being edited. */
		SLATE_ARGUMENT(bool, bNameMediaSource)
	SLATE_END_ARGS()

public:

	/** Stops receiving samples. */
	virtual ~SMediaPlayerEditorMetadata() override;

	/**
	 * Construct this widget
	 *
	 * @param InArgs The declaration data for this widget.
	 * @param InMediaPlayer The media player whose metadata samples are listed.
	 */
	void Construct(const FArguments& InArgs, UMediaPlayer& InMediaPlayer);

private:

	/** An entry of the list, one per sample received. */
	using FEntryPtr = TSharedPtr<UE::MediaPlayerEditor::Private::FMetadataEntry>;

	/**
	 * Moves the queued samples into the list.
	 *
	 * Runs from the core ticker rather than from Tick, which stops while the tab is in the background and would let the
	 * queue fill up, making the facade drop the newest samples.
	 */
	bool HandleTicker(float DeltaTime);

	/** Makes the list row that shows an entry. */
	TSharedRef<ITableRow> HandleGenerateRow(FEntryPtr InEntry, const TSharedRef<STableViewBase>& InOwnerTable);

	/** Removes the oldest entries beyond the list size set in the editor settings. */
	void TrimEntries();

	/** Empties the list and resets the number of samples received. */
	FReply HandleClearClicked();

	/** Saves the editor settings changed in the settings menu and applies the list size. */
	void HandleSettingsChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/**
	 * Explains why no metadata arrives: the media source was opened with its Capture Ancillary option off, or the
	 * player's metadata track is disabled. Empty otherwise.
	 */
	FText HandleHintText() const;

	/** Returns the whole payload of the selected entry, or empty text if none is selected. */
	FText HandleSelectedPayloadText() const;

	/** Returns the number of samples received since the list was last cleared. */
	FText HandleSummaryText() const;

private:

	/** The media player whose metadata samples are listed. Not kept alive by this widget. */
	TWeakObjectPtr<UMediaPlayer> MediaPlayer;

	/** Whether hints name the media source. See the bNameMediaSource argument. */
	bool bNameMediaSource = true;
	/** Filled with the media player's metadata samples, and emptied into the list by HandleTicker. */
	TSharedPtr<FMediaBinarySampleQueue, ESPMode::ThreadSafe> SampleQueue;

	/** The listed entries, oldest first. */
	TArray<FEntryPtr> Entries;

	/** Shows Entries. */
	TSharedPtr<SListView<FEntryPtr>> ListView;

	/** Runs HandleTicker. */
	FTSTicker::FDelegateHandle TickerHandle;

	/** Samples received since the list was last cleared, including those no longer listed. */
	int64 NumReceived = 0;
};
