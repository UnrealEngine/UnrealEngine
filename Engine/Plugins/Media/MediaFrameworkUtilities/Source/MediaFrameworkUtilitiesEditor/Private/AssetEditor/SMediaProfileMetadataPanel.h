// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class UMediaPlayer;
class UMediaProfile;

/**
 * Lists the metadata samples received by the preview players of a media profile's selected media sources, in one column
 * per source. A player's list keeps receiving samples while the player is not shown, until the panel closes, so selecting
 * its source again shows its whole history.
 */
class SMediaProfileMetadataPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMediaProfileMetadataPanel)
		{ }
	SLATE_END_ARGS()

	virtual ~SMediaProfileMetadataPanel() override;

	void Construct(const FArguments& InArgs, UMediaProfile* InMediaProfile, const TArray<int32>& InMediaSourceIndices);

	/** Sets the selected media sources, by their index in the profile. */
	void SetMediaSourceIndices(const TArray<int32>& InMediaSourceIndices);

private:
	/** The number of selected media sources shown, from the top. */
	static constexpr int32 MaxColumns = 4;

	/** A selected media source shown as a column, with its player while it is open. */
	struct FColumn
	{
		int32 MediaSourceIndex = INDEX_NONE;
		TWeakObjectPtr<UMediaPlayer> MediaPlayer;

		bool operator==(const FColumn& Other) const
		{
			return MediaSourceIndex == Other.MediaSourceIndex && MediaPlayer == Other.MediaPlayer;
		}
	};
	using FColumns = TArray<FColumn, TInlineAllocator<MaxColumns>>;

	/**
	 * Rebuilds the columns when the shown media sources or their players change, since a player exists only while its source
	 * is open, and drops the lists of players that no longer exist.
	 * Runs every frame on the core ticker rather than an active timer, which does not run while the tab is in the background.
	 */
	bool HandleTicker(float InDeltaTime);

	FColumns FindColumns() const;

	/** Gets the list of a player's metadata samples, creating it the first time the player is shown. */
	TSharedRef<SWidget> GetOrCreateMetadataList(UMediaPlayer& InMediaPlayer);

	void Refresh();

	TWeakObjectPtr<UMediaProfile> MediaProfile;

	/** The first selected media sources, up to MaxColumns, sorted from the top. */
	TArray<int32> MediaSourceIndices;

	/** The columns the panel's content was made for. */
	FColumns DisplayedColumns;

	/** The lists of the players shown since the panel opened, shown or not. */
	TMap<TWeakObjectPtr<UMediaPlayer>, TSharedRef<SWidget>> MetadataLists;

	TSharedPtr<SBox> Content;

	FTSTicker::FDelegateHandle TickerHandle;
};
