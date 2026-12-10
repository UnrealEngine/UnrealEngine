// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMediaProfileSourcePlayersPanel.h"

#include "MediaPlayer.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMediaProfileSourcePlayersPanel"

namespace UE::MediaProfileEditor::Private
{
	TSharedRef<SWidget> MakeSourcePlayersPanelMessage(const FText& InMessage)
	{
		return SNew(SBox)
			.Padding(12.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(InMessage)
			];
	}
}

SMediaProfileSourcePlayersPanel::~SMediaProfileSourcePlayersPanel()
{
	FTSTicker::RemoveTicker(TickerHandle);
}

void SMediaProfileSourcePlayersPanel::Construct(const FArguments& InArgs, UMediaProfile* InMediaProfile, const TArray<int32>& InMediaSourceIndices)
{
	CreatePlayerWidget = InArgs._CreatePlayerWidget;
	NoSelectionText = InArgs._NoSelectionText;
	MediaProfile = InMediaProfile;

	ChildSlot
	[
		SAssignNew(Content, SBox)
	];

	SetMediaSourceIndices(InMediaSourceIndices);

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SMediaProfileSourcePlayersPanel::HandleTicker));
}

void SMediaProfileSourcePlayersPanel::SetMediaSourceIndices(const TArray<int32>& InMediaSourceIndices)
{
	// Truncate before sorting: the first selected sources in the reported order are the ones the editor opens for preview
	MediaSourceIndices = InMediaSourceIndices;
	if (MediaSourceIndices.Num() > MaxColumns)
	{
		MediaSourceIndices.SetNum(MaxColumns);
	}
	MediaSourceIndices.Sort();

	// Now rather than on the next tick, so a newly opened player's widget misses none of its samples
	Refresh();
}

bool SMediaProfileSourcePlayersPanel::HandleTicker(float InDeltaTime)
{
	for (TMap<TWeakObjectPtr<UMediaPlayer>, TSharedRef<SWidget>>::TIterator It = PlayerWidgets.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	if (FindColumns() != DisplayedColumns)
	{
		Refresh();
	}
	return true;
}

SMediaProfileSourcePlayersPanel::FColumns SMediaProfileSourcePlayersPanel::FindColumns() const
{
	const UMediaProfile* Profile = MediaProfile.Get();
	const UMediaProfilePlaybackManager* PlaybackManager = Profile ? Profile->GetPlaybackManager() : nullptr;

	FColumns Columns;
	for (const int32 MediaSourceIndex : MediaSourceIndices)
	{
		FColumn& Column = Columns.AddDefaulted_GetRef();
		Column.MediaSourceIndex = MediaSourceIndex;
		Column.MediaPlayer = PlaybackManager ? PlaybackManager->GetSourceMediaPlayerFromIndex(MediaSourceIndex) : nullptr;
		Column.bHasMediaPlayer = Column.MediaPlayer.IsValid();
	}
	return Columns;
}

TSharedRef<SWidget> SMediaProfileSourcePlayersPanel::GetOrCreatePlayerWidget(UMediaPlayer& InMediaPlayer)
{
	if (const TSharedRef<SWidget>* PlayerWidget = PlayerWidgets.Find(&InMediaPlayer))
	{
		return *PlayerWidget;
	}

	return PlayerWidgets.Add(&InMediaPlayer, CreatePlayerWidget ? CreatePlayerWidget(InMediaPlayer) : SNullWidget::NullWidget);
}

void SMediaProfileSourcePlayersPanel::Refresh()
{
	using namespace UE::MediaProfileEditor::Private;

	DisplayedColumns = FindColumns();

	if (!MediaProfile.IsValid() || DisplayedColumns.IsEmpty())
	{
		Content->SetContent(MakeSourcePlayersPanelMessage(NoSelectionText));
		return;
	}

	const TSharedRef<SSplitter> Splitter = SNew(SSplitter);
	for (const FColumn& Column : DisplayedColumns)
	{
		UMediaPlayer* MediaPlayer = Column.MediaPlayer.Get();

		Splitter->AddSlot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("BoldFont"))
				// Read when painted, so a renamed source shows its new label
				.Text_Lambda([WeakProfile = MediaProfile, MediaSourceIndex = Column.MediaSourceIndex]()
				{
					UMediaProfile* Profile = WeakProfile.Get();
					return Profile
						? FText::Format(LOCTEXT("ColumnLabelFormat", "Media Source {0}: {1}"), MediaSourceIndex + 1, FText::FromString(Profile->GetLabelForMediaSource(MediaSourceIndex)))
						: FText::GetEmpty();
				})
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				MediaPlayer
					? GetOrCreatePlayerWidget(*MediaPlayer)
					: MakeSourcePlayersPanelMessage(LOCTEXT("MediaSourceNotOpen", "The media source is not open."))
			]
		];
	}
	Content->SetContent(Splitter);
}

#undef LOCTEXT_NAMESPACE
