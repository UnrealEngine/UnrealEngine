// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMediaPlayerEditorMetadata.h"

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "IDetailsView.h"
#include "IMediaBinarySample.h"
#include "Input/Reply.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlaylist.h"
#include "MediaSource.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timecode.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Shared/MediaPlayerEditorSettings.h"
#include "Styling/AppStyle.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SMediaPlayerEditorMetadata"

namespace UE::MediaPlayerEditor::Private
{
	/** The category of the editor settings the Metadata tab's settings menu shows. */
	const FName MetadataSettingsCategory("Metadata");

	/** Media sources that have a bool media option of this name only deliver metadata if it is on when the media opens. */
	const FName CaptureAncillaryOptionName("CaptureAncillary");

	/** Most samples queued between two updates of the list, later ones being dropped, and most moved into it per update. */
	constexpr int32 MaxQueuedSamples = 256;

	/** The list shows each payload on one line, truncated to this many characters. */
	constexpr int32 PayloadLineChars = 256;

	/** The columns of the list. */
	const FName TimeColumnName("Time");
	const FName TimecodeColumnName("Timecode");
	const FName SizeColumnName("Size");
	const FName PayloadColumnName("Payload");

	/** A metadata sample as the list shows it. */
	struct FMetadataEntry
	{
		/** The sample's time, as the media player reports it. */
		FText Time;

		/** The sample's timecode, or empty text if it has none. */
		FText Timecode;

		/** The payload size in bytes. */
		FText Size;

		/** The whole payload, shown when the entry is selected. Made once, since the selected payload is shown every frame. */
		FText Payload;

		/** The payload on a single line, for the list. */
		FText PayloadLine;
	};

	/**
	 * A bounded metadata sample queue whose capacity check takes the queue lock. The facade checks the capacity from the
	 * media thread while the ticker dequeues, and the base class reads the sample count without the lock.
	 */
	class FMetadataSampleQueue
		: public FMediaBinarySampleQueue
	{
	public:

		explicit FMetadataSampleQueue(int32 InMaxSamplesInQueue)
			: FMediaBinarySampleQueue(InMaxSamplesInQueue)
		{
		}

		//~ Begin TMediaSampleSink
		virtual bool CanAcceptSamples(int32 NumSamples) const override
		{
			FScopeLock Lock(&CriticalSection);
			return FMediaBinarySampleQueue::CanAcceptSamples(NumSamples);
		}
		//~ End TMediaSampleSink
	};

	/**
	 * Whether the first NumBytes of Data are well-formed UTF-8 with no control characters other than tabs and line
	 * breaks. A character that starts within NumBytes is checked whole, against the AvailableSize bytes of Data.
	 */
	bool IsPrintableUtf8(const uint8* Data, int32 NumBytes, int32 AvailableSize)
	{
		int32 Index = 0;
		while (Index < NumBytes)
		{
			const uint8 Lead = Data[Index];
			if (Lead < 0x80)
			{
				if ((Lead < 0x20 && Lead != '\t' && Lead != '\n' && Lead != '\r') || Lead == 0x7F)
				{
					return false;
				}
				++Index;
				continue;
			}

			int32 NumContinuationBytes = 0;
			uint32 Codepoint = 0;
			uint32 MinCodepoint = 0;
			if ((Lead & 0xE0) == 0xC0)
			{
				NumContinuationBytes = 1;
				Codepoint = Lead & 0x1F;
				MinCodepoint = 0x80;
			}
			else if ((Lead & 0xF0) == 0xE0)
			{
				NumContinuationBytes = 2;
				Codepoint = Lead & 0x0F;
				MinCodepoint = 0x800;
			}
			else if ((Lead & 0xF8) == 0xF0)
			{
				NumContinuationBytes = 3;
				Codepoint = Lead & 0x07;
				MinCodepoint = 0x10000;
			}
			else
			{
				return false;
			}

			if (AvailableSize - Index <= NumContinuationBytes)
			{
				return false;
			}

			for (int32 Offset = 1; Offset <= NumContinuationBytes; ++Offset)
			{
				const uint8 Continuation = Data[Index + Offset];
				if ((Continuation & 0xC0) != 0x80)
				{
					return false;
				}
				Codepoint = (Codepoint << 6) | (Continuation & 0x3F);
			}

			// Overlong encodings, UTF-16 surrogates and values past Unicode are not valid UTF-8.
			if (Codepoint < MinCodepoint || Codepoint > 0x10FFFF || (Codepoint >= 0xD800 && Codepoint <= 0xDFFF))
			{
				return false;
			}

			// C1 control characters.
			if (Codepoint <= 0x9F)
			{
				return false;
			}

			Index += NumContinuationBytes + 1;
		}

		return true;
	}

	/**
	 * Returns a metadata payload as text when it is printable UTF-8, and as hex otherwise, truncated to MaxBytes and marked
	 * with "..." when cut. Only the bytes that can be shown are checked, so a payload whose invalid bytes all lie past
	 * MaxBytes is shown as truncated text.
	 */
	FString DescribeMetadataPayload(const uint8* Data, int32 Size, int32 MaxBytes)
	{
		if (Data == nullptr)
		{
			return FString();
		}

		// Metadata text such as NDI's is sent with a terminating NUL, which is not shown; the Bytes column still counts it.
		// Any other zero byte makes the payload binary.
		const int32 TextSize = (Size > 0 && Data[Size - 1] == 0) ? Size - 1 : Size;

		// Only the part that can be shown is checked, so a large payload costs no more than a small one.
		const int32 TextLimit = FMath::Max(MaxBytes, 1);
		const int32 NumCheckedBytes = FMath::Min(TextSize, TextLimit);
		// A payload of only NULs has no text to show, so it is shown as hex like other binary data.
		if ((TextSize == 0 && Size > 0) || !IsPrintableUtf8(Data, NumCheckedBytes, TextSize))
		{
			const int32 NumHexBytes = FMath::Clamp(MaxBytes, 1, Size);
			FString Hex = BytesToHex(Data, NumHexBytes);
			if (NumHexBytes < Size)
			{
				Hex += TEXT("...");
			}
			return Hex;
		}

		int32 NumTextBytes = TextSize;
		if (NumTextBytes > TextLimit)
		{
			// Cut before a character boundary rather than through a multi-byte character.
			NumTextBytes = TextLimit;
			while (NumTextBytes > 0 && (Data[NumTextBytes] & 0xC0) == 0x80)
			{
				--NumTextBytes;
			}
		}

		const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Data), NumTextBytes);
		FString Result = FString::ConstructFromPtrSize(Text.Get(), Text.Length());
		if (NumTextBytes < TextSize)
		{
			Result += TEXT("...");
		}
		return Result;
	}

	/**
	 * Returns a described payload on one line, for the list: line breaks and tabs become spaces, and it is truncated to
	 * MaxLineChars, marked with "...", without splitting a character in two.
	 */
	FString MakeMetadataPayloadLine(const FString& Payload, int32 MaxLineChars)
	{
		FString Line = Payload;
		if (Line.Len() > MaxLineChars)
		{
			// Where TCHAR is UTF-16, characters past U+FFFF take two TCHARs.
			int32 NumChars = MaxLineChars;
			if (NumChars > 0 && StringConv::IsHighSurrogate(Line[NumChars - 1]))
			{
				--NumChars;
			}
			Line = Line.Left(NumChars) + TEXT("...");
		}
		Line.ReplaceCharInline(TEXT('\r'), TEXT(' '));
		Line.ReplaceCharInline(TEXT('\n'), TEXT(' '));
		Line.ReplaceCharInline(TEXT('\t'), TEXT(' '));
		return Line;
	}

	/** A row of the list, showing one entry. */
	class SMetadataEntryRow
		: public SMultiColumnTableRow<TSharedPtr<FMetadataEntry>>
	{
	public:

		SLATE_BEGIN_ARGS(SMetadataEntryRow) { }
		SLATE_END_ARGS()

		/** Construct this widget to show InEntry. */
		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, const TSharedPtr<FMetadataEntry>& InEntry)
		{
			Entry = InEntry;

			SMultiColumnTableRow<TSharedPtr<FMetadataEntry>>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
		}

		//~ Begin SMultiColumnTableRow
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (ColumnName == TimeColumnName)
			{
				return SNew(STextBlock).Text(Entry->Time);
			}
			if (ColumnName == TimecodeColumnName)
			{
				return SNew(STextBlock).Text(Entry->Timecode);
			}
			if (ColumnName == SizeColumnName)
			{
				return SNew(STextBlock).Text(Entry->Size);
			}
			if (ColumnName == PayloadColumnName)
			{
				return SNew(STextBlock)
					.Text(Entry->PayloadLine)
					.ToolTipText(Entry->Payload);
			}

			return SNullWidget::NullWidget;
		}
		//~ End SMultiColumnTableRow

	private:

		/** The entry this row shows. */
		TSharedPtr<FMetadataEntry> Entry;
	};
}


/* SMediaPlayerEditorMetadata interface
 *****************************************************************************/

SMediaPlayerEditorMetadata::~SMediaPlayerEditorMetadata()
{
	FTSTicker::RemoveTicker(TickerHandle);
}

void SMediaPlayerEditorMetadata::Construct(const FArguments& InArgs, UMediaPlayer& InMediaPlayer)
{
	using namespace UE::MediaPlayerEditor::Private;

	MediaPlayer = &InMediaPlayer;
	bNameMediaSource = InArgs._bNameMediaSource;

	FDetailsViewArgs SettingsViewArgs;
	SettingsViewArgs.bAllowSearch = false;
	SettingsViewArgs.bHideSelectionTip = true;
	SettingsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	const TSharedRef<IDetailsView> SettingsView = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(SettingsViewArgs);
	SettingsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& PropertyAndParent)
	{
		return PropertyAndParent.Property.GetMetaData(TEXT("Category")) == MetadataSettingsCategory.ToString();
	}));
	SettingsView->OnFinishedChangingProperties().AddSP(this, &SMediaPlayerEditorMetadata::HandleSettingsChanged);
	SettingsView->SetObject(GetMutableDefault<UMediaPlayerEditorSettings>());

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.Text(this, &SMediaPlayerEditorMetadata::HandleSummaryText)
					]

				+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SButton)
							.Text(LOCTEXT("ClearButtonLabel", "Clear"))
							.ToolTipText(LOCTEXT("ClearButtonToolTip", "Remove all samples from the list"))
							.OnClicked(this, &SMediaPlayerEditorMetadata::HandleClearClicked)
					]

				+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SComboButton)
							.HasDownArrow(false)
							.ButtonStyle(FAppStyle::Get(), "SimpleButton")
							.ToolTipText(LOCTEXT("SettingsButtonToolTip", "Metadata tab settings"))
							.ButtonContent()
							[
								SNew(SImage)
									.Image(FAppStyle::GetBrush("Icons.Settings"))
									.ColorAndOpacity(FSlateColor::UseForeground())
							]
							.MenuContent()
							[
								SNew(SBox)
									.MinDesiredWidth(400.0f)
									[
										SettingsView
									]
							]
					]
			]

		+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f, 0.0f, 4.0f, 4.0f)
			[
				SNew(SHorizontalBox)
					.Visibility_Lambda([this]() { return HandleHintText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })

				+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SImage)
							.Image(FAppStyle::GetBrush("Icons.Warning"))
					]

				+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.AutoWrapText(true)
							.Text(this, &SMediaPlayerEditorMetadata::HandleHintText)
					]
			]

		+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SSplitter)
					.Orientation(Orient_Vertical)

				+ SSplitter::Slot()
					.Value(0.7f)
					[
						SAssignNew(ListView, SListView<FEntryPtr>)
							.ListItemsSource(&Entries)
							.SelectionMode(ESelectionMode::Single)
							.OnGenerateRow(this, &SMediaPlayerEditorMetadata::HandleGenerateRow)
							.HeaderRow
							(
								SNew(SHeaderRow)

								+ SHeaderRow::Column(TimeColumnName)
									.DefaultLabel(LOCTEXT("TimeColumnHeader", "Time"))
									.FillWidth(0.15f)

								+ SHeaderRow::Column(TimecodeColumnName)
									.DefaultLabel(LOCTEXT("TimecodeColumnHeader", "Timecode"))
									.FillWidth(0.15f)

								+ SHeaderRow::Column(SizeColumnName)
									.DefaultLabel(LOCTEXT("SizeColumnHeader", "Bytes"))
									.FillWidth(0.1f)

								+ SHeaderRow::Column(PayloadColumnName)
									.DefaultLabel(LOCTEXT("PayloadColumnHeader", "Payload"))
									.FillWidth(0.6f)
							)
					]

				+ SSplitter::Slot()
					.Value(0.3f)
					[
						SNew(SMultiLineEditableTextBox)
							.IsReadOnly(true)
							.AutoWrapText(true)
							.Text(this, &SMediaPlayerEditorMetadata::HandleSelectedPayloadText)
							.HintText(LOCTEXT("PayloadHintText", "Select a sample to see its whole payload."))
					]
			]
	];

	SampleQueue = MakeShared<FMetadataSampleQueue, ESPMode::ThreadSafe>(MaxQueuedSamples);
	InMediaPlayer.GetPlayerFacade()->AddMetadataSampleSink(SampleQueue.ToSharedRef());

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SMediaPlayerEditorMetadata::HandleTicker));
}


/* SMediaPlayerEditorMetadata implementation
 *****************************************************************************/

bool SMediaPlayerEditorMetadata::HandleTicker(float DeltaTime)
{
	using namespace UE::MediaPlayerEditor::Private;

	const int32 MaxPayloadBytes = FMath::Max(1, GetDefault<UMediaPlayerEditorSettings>()->MaxMetadataPayloadBytes);

	// The facade fills the queue from the media thread while this drains it, so bound the work done per tick.
	int32 NumSamples = 0;

	bool bAddedEntries = false;
	TSharedPtr<IMediaBinarySample, ESPMode::ThreadSafe> Sample;

	while (NumSamples++ < MaxQueuedSamples && SampleQueue->Dequeue(Sample))
	{
		if (!Sample.IsValid())
		{
			continue;
		}

		const TSharedRef<FMetadataEntry> Entry = MakeShared<FMetadataEntry>();
		Entry->Time = FText::FromString(Sample->GetTime().Time.ToString());

		const TOptional<FTimecode> Timecode = Sample->GetTimecode();
		Entry->Timecode = Timecode.IsSet() ? FText::FromString(Timecode->ToString()) : FText::GetEmpty();

		const int32 Size = static_cast<int32>(FMath::Min(Sample->GetSize(), static_cast<uint32>(MAX_int32)));
		Entry->Size = FText::AsNumber(Size);
		const FString Payload = DescribeMetadataPayload(static_cast<const uint8*>(Sample->GetData()), Size, MaxPayloadBytes);
		Entry->Payload = FText::FromString(Payload);

		Entry->PayloadLine = FText::FromString(MakeMetadataPayloadLine(Payload, PayloadLineChars));

		Entries.Add(Entry);
		++NumReceived;
		bAddedEntries = true;
	}

	if (bAddedEntries)
	{
		TrimEntries();
		ListView->RequestListRefresh();

		// Follow new samples unless one is selected for reading.
		if (ListView->GetNumItemsSelected() == 0)
		{
			ListView->ScrollToBottom();
		}
	}

	return true;
}

TSharedRef<ITableRow> SMediaPlayerEditorMetadata::HandleGenerateRow(FEntryPtr InEntry, const TSharedRef<STableViewBase>& InOwnerTable)
{
	return SNew(UE::MediaPlayerEditor::Private::SMetadataEntryRow, InOwnerTable, InEntry);
}

void SMediaPlayerEditorMetadata::TrimEntries()
{
	const int32 MaxEntries = FMath::Max(1, GetDefault<UMediaPlayerEditorSettings>()->MaxListedMetadataSamples);

	if (Entries.Num() > MaxEntries)
	{
		Entries.RemoveAt(0, Entries.Num() - MaxEntries);
	}
}

FReply SMediaPlayerEditorMetadata::HandleClearClicked()
{
	SampleQueue->RequestFlush();
	Entries.Reset();
	NumReceived = 0;
	ListView->RequestListRefresh();

	return FReply::Handled();
}

void SMediaPlayerEditorMetadata::HandleSettingsChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	GetMutableDefault<UMediaPlayerEditorSettings>()->SaveConfig();

	TrimEntries();
	ListView->RequestListRefresh();
}

FText SMediaPlayerEditorMetadata::HandleHintText() const
{
	using namespace UE::MediaPlayerEditor::Private;

	if (!MediaPlayer.IsValid() || !MediaPlayer->IsReady())
	{
		return FText::GetEmpty();
	}

	const int32 NumMetadataTracks = MediaPlayer->GetNumTracks(EMediaPlayerTrack::Metadata);
	if (NumMetadataTracks > 0)
	{
		return (MediaPlayer->GetSelectedTrack(EMediaPlayerTrack::Metadata) == INDEX_NONE)
			? LOCTEXT("MetadataTrackDisabledHint", "The metadata track is disabled. Select it in Playback Options > Tracks > Metadata.")
			: FText::GetEmpty();
	}

	// The player only has a metadata track if the option was on when the media opened, whatever its value now.
	UMediaPlaylist* Playlist = MediaPlayer->GetPlaylist();
	const UMediaSource* Source = (Playlist != nullptr) ? Playlist->Get(MediaPlayer->GetPlaylistIndex()) : nullptr;
	if (Source == nullptr || !Source->HasMediaOption(CaptureAncillaryOptionName))
	{
		return FText::GetEmpty();
	}

	if (!bNameMediaSource)
	{
		return LOCTEXT("CaptureAncillaryOffHint", "Capture Ancillary was off when the media opened. Turn it on and reopen the media.");
	}

	return FText::Format(LOCTEXT("CaptureAncillaryOffOnSourceHint", "Capture Ancillary was off on {0} when it opened. Turn it on and reopen the media."),
		FText::FromString(Source->GetName()));
}

FText SMediaPlayerEditorMetadata::HandleSelectedPayloadText() const
{
	const TArray<FEntryPtr> SelectedEntries = ListView->GetSelectedItems();

	return (SelectedEntries.Num() > 0) ? SelectedEntries[0]->Payload : FText::GetEmpty();
}

FText SMediaPlayerEditorMetadata::HandleSummaryText() const
{
	return FText::Format(LOCTEXT("SummaryText", "{0} {0}|plural(one=sample,other=samples) received"), NumReceived);
}

#undef LOCTEXT_NAMESPACE
