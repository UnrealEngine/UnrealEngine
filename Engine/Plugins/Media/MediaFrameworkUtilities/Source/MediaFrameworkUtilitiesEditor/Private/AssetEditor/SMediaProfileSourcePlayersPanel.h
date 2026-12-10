// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class UMediaPlayer;
class UMediaProfile;

/**
 * Shows a widget for the preview player of each of a media profile's selected media sources, in one column per source. A
 * player's widget is kept while the player exists, until the panel closes, so selecting its source again shows the same
 * widget, ex: with the metadata samples it received meanwhile.
 */
class SMediaProfileSourcePlayersPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMediaProfileSourcePlayersPanel)
		{ }
		/** Makes the widget shown for a media source's player. */
		SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(UMediaPlayer&)>, CreatePlayerWidget)
		/** Shown when no media source is selected. */
		SLATE_ARGUMENT(FText, NoSelectionText)
	SLATE_END_ARGS()

	virtual ~SMediaProfileSourcePlayersPanel() override;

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

		/** Whether the column was made with a player: two invalid weak pointers compare equal, a destroyed player and none. */
		bool bHasMediaPlayer = false;

		bool operator==(const FColumn& Other) const
		{
			return MediaSourceIndex == Other.MediaSourceIndex && bHasMediaPlayer == Other.bHasMediaPlayer && MediaPlayer == Other.MediaPlayer;
		}
	};
	using FColumns = TArray<FColumn, TInlineAllocator<MaxColumns>>;

	/**
	 * Rebuilds the columns when the shown media sources or their players change, since a player exists only while its source
	 * is open, and drops the widgets of players that no longer exist.
	 * Runs every frame on the core ticker rather than an active timer, which does not run while the tab is in the background.
	 */
	bool HandleTicker(float InDeltaTime);

	FColumns FindColumns() const;

	/** Gets a player's widget, creating it the first time the player is shown. */
	TSharedRef<SWidget> GetOrCreatePlayerWidget(UMediaPlayer& InMediaPlayer);

	void Refresh();

	TFunction<TSharedRef<SWidget>(UMediaPlayer&)> CreatePlayerWidget;

	FText NoSelectionText;

	TWeakObjectPtr<UMediaProfile> MediaProfile;

	/** The first selected media sources, up to MaxColumns, sorted from the top. */
	TArray<int32> MediaSourceIndices;

	/** The columns the panel's content was made for. */
	FColumns DisplayedColumns;

	/** The widgets of the players shown since the panel opened, shown or not. */
	TMap<TWeakObjectPtr<UMediaPlayer>, TSharedRef<SWidget>> PlayerWidgets;

	TSharedPtr<SBox> Content;

	FTSTicker::FDelegateHandle TickerHandle;
};
