// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/SoundDashboardViewFactory.h"

#include "Algo/Accumulate.h"
#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "Messages/SoundTraceMessages.h"
#include "Misc/EnumClassFlags.h"
#include "Providers/SoundTraceProvider.h"
#include "SoundDashboardCommands.h"
#include "Views/SAudioFilterBar.h"

#if WITH_EDITOR
#include "Audio/AudioDebug.h"
#include "AudioDeviceManager.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace FSoundDashboardViewFactoryPrivate
	{
		const FSoundDashboardEntry& CastEntry(const IDashboardDataTreeViewEntry& InData)
		{
			return static_cast<const FSoundDashboardEntry&>(InData);
		};

		FSoundDashboardEntry& CastEntry(IDashboardDataTreeViewEntry& InData)
		{
			return static_cast<FSoundDashboardEntry&>(InData);
		};

		float GetLastEntryArrayValue(const ::Audio::TCircularAudioBuffer<FDataPoint>& InDataPoints)
		{
			if (InDataPoints.Num() > 0)
			{
				const ::Audio::DisjointedArrayView<const FDataPoint> DataPointsDisjointedArrayView = InDataPoints.PeekInPlace(InDataPoints.Num());
				return DataPointsDisjointedArrayView.FirstBuffer.Last().Value;
			}

			return 0.0f;
		};

		bool SetFilteredVisibility(IDashboardDataTreeViewEntry& InEntry, const FString& InFilterString)
		{
			FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

			bool bEntryMatchesTextFilter = SoundEntry.GetDisplayName().ToString().Contains(InFilterString);

			if (bEntryMatchesTextFilter)
			{
				SoundEntry.bIsVisible = true;
			}
			else
			{
				bool bChildMatchesTextFilter = false;

				for (const TSharedPtr<IDashboardDataTreeViewEntry>& SoundEntryChild : SoundEntry.Children)
				{
					if (SoundEntryChild.IsValid() && SetFilteredVisibility(*SoundEntryChild, InFilterString))
					{
						bChildMatchesTextFilter = true;
						break;
					}
				}

				SoundEntry.bIsVisible = bChildMatchesTextFilter;
			}

			return SoundEntry.bIsVisible;
		}

		void ResetVisibility(IDashboardDataTreeViewEntry& InEntry)
		{
			FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

			SoundEntry.bIsVisible = true;

			for (const TSharedPtr<IDashboardDataTreeViewEntry>& SoundEntryChild : SoundEntry.Children)
			{
				if (SoundEntryChild.IsValid())
				{
					ResetVisibility(*SoundEntryChild);
				}
			}
		}

#if WITH_EDITOR
		void SetMuteSolo(const IDashboardDataTreeViewEntry& InEntry, const EMuteSoloMode InMuteSoloMode, const bool bInOnOff)
		{
#if ENABLE_AUDIO_DEBUG
			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				::Audio::FAudioDebugger& AudioDebugger = AudioDeviceManager->GetDebugger();

				const FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

				const FName SoundAssetDisplayName(SoundEntry.GetDisplayName().ToString());

				const bool bIsSoundCueType = SoundEntry.EntryType == ESoundDashboardEntryType::SoundCue || SoundEntry.EntryType == ESoundDashboardEntryType::SoundCueTemplate;

				if (!bIsSoundCueType)
				{
					switch (InMuteSoloMode)
					{
						case EMuteSoloMode::Mute:
							AudioDebugger.SetMuteSoundWave(SoundAssetDisplayName, bInOnOff);
							break;

						case EMuteSoloMode::Solo:
							AudioDebugger.SetSoloSoundWave(SoundAssetDisplayName, bInOnOff);
							break;

						default:
							break;
					}
				}

				for (const TSharedPtr<IDashboardDataTreeViewEntry>& SoundEntryChild : SoundEntry.Children)
				{
					if (SoundEntryChild.IsValid())
					{
						SetMuteSolo(*SoundEntryChild, InMuteSoloMode, bInOnOff);
					}
				}
			}
#endif // ENABLE_AUDIO_DEBUG
		}

		void ToggleMuteSolo(const IDashboardDataTreeViewEntry& InEntry, const EMuteSoloMode InMuteSoloMode)
		{
#if ENABLE_AUDIO_DEBUG
			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				::Audio::FAudioDebugger& AudioDebugger = AudioDeviceManager->GetDebugger();

				const FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

				const FName SoundAssetDisplayName(SoundEntry.GetDisplayName().ToString());

				const bool bIsSoundCueType = SoundEntry.EntryType == ESoundDashboardEntryType::SoundCue || SoundEntry.EntryType == ESoundDashboardEntryType::SoundCueTemplate;

				if (!bIsSoundCueType)
				{
					switch (InMuteSoloMode)
					{
						case EMuteSoloMode::Mute:
							AudioDebugger.ToggleMuteSoundWave(SoundAssetDisplayName);
							break;

						case EMuteSoloMode::Solo:
							AudioDebugger.ToggleSoloSoundWave(SoundAssetDisplayName);
							break;

						default:
							break;
					}
				}

				for (const TSharedPtr<IDashboardDataTreeViewEntry>& SoundEntryChild : SoundEntry.Children)
				{
					if (SoundEntryChild.IsValid())
					{
						ToggleMuteSolo(*SoundEntryChild, InMuteSoloMode);
					}
				}
			}
#endif // ENABLE_AUDIO_DEBUG
		}

		bool IsMuteSolo(const IDashboardDataTreeViewEntry& InEntry, const bool bInCheckChildren, const EMuteSoloMode InMuteSoloMode)
		{
#if ENABLE_AUDIO_DEBUG
			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				::Audio::FAudioDebugger& AudioDebugger = AudioDeviceManager->GetDebugger();

				const FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

				const FName SoundAssetDisplayName(SoundEntry.GetDisplayName().ToString());

				const bool bIsSoundCueType = SoundEntry.EntryType == ESoundDashboardEntryType::SoundCue || SoundEntry.EntryType == ESoundDashboardEntryType::SoundCueTemplate;

				if (!bIsSoundCueType)
				{
					switch (InMuteSoloMode)
					{
						case EMuteSoloMode::Mute:
						{
							if (AudioDebugger.IsMuteSoundWave(SoundAssetDisplayName))
							{
								return true;
							}

							break;
						}

						case EMuteSoloMode::Solo:
						{
							if (AudioDebugger.IsSoloSoundWave(SoundAssetDisplayName))
							{
								return true;
							}

							break;
						}

						default:
							break;
					}
				}

				if (bInCheckChildren)
				{
					uint32 NumChildrenMuteSolo = 0;

					for (const TSharedPtr<IDashboardDataTreeViewEntry>& SoundEntryChild : SoundEntry.Children)
					{
						if (SoundEntryChild.IsValid() && IsMuteSolo(*SoundEntryChild, true /*bInCheckChildren*/, InMuteSoloMode))
						{
							++NumChildrenMuteSolo;
						}
					}

					const bool bAllChildrenMuteSolo = !SoundEntry.Children.IsEmpty() && NumChildrenMuteSolo == SoundEntry.Children.Num();

					return bAllChildrenMuteSolo;
				}
			}
#endif // ENABLE_AUDIO_DEBUG

			return false;
		}
#endif // WITH_EDITOR


		constexpr ESoundDashboardFilterFlags AllFilterFlags = 
			ESoundDashboardFilterFlags::MetaSound        |
			ESoundDashboardFilterFlags::SoundCue         |
			ESoundDashboardFilterFlags::ProceduralSource |
			ESoundDashboardFilterFlags::SoundWave        |
			ESoundDashboardFilterFlags::SoundCueTemplate |
			ESoundDashboardFilterFlags::Pinned           |
			ESoundDashboardFilterFlags::Hidden;
	} // namespace FSoundDashboardViewFactoryPrivate


	FSoundDashboardViewFactory::FSoundDashboardViewFactory()
	{
		FTraceModule& AudioInsightsTraceModule = static_cast<FTraceModule&>(FAudioInsightsModule::GetChecked().GetTraceModule());

		const TSharedPtr<FSoundTraceProvider> SoundsTraceProvider = MakeShared<FSoundTraceProvider>();

		AudioInsightsTraceModule.AddTraceProvider(SoundsTraceProvider);

		Providers = TArray<TSharedPtr<FTraceProviderBase>>
		{
			SoundsTraceProvider
		};
		
		FSoundDashboardCommands::Register();

		BindCommands();
	}

	FSoundDashboardViewFactory::~FSoundDashboardViewFactory()
	{
		FSoundDashboardCommands::Unregister();
	}

	FName FSoundDashboardViewFactory::GetName() const
	{
		return "Sounds";
	}

	FText FSoundDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_Sounds_DisplayName", "Sounds");
	}

	FSlateIcon FSoundDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Tab");
	}

	EDefaultDashboardTabStack FSoundDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::Analysis;
	}

	void FSoundDashboardViewFactory::BindCommands()
	{
		CommandList = MakeShared<FUICommandList>();

		const FSoundDashboardCommands& Commands = FSoundDashboardCommands::Get();

		CommandList->MapAction(Commands.GetPinCommand(), FExecuteAction::CreateRaw(this, &FSoundDashboardViewFactory::PinSound));
#if WITH_EDITOR
		CommandList->MapAction(Commands.GetBrowseCommand(), FExecuteAction::CreateRaw(this, &FSoundDashboardViewFactory::BrowseSoundAsset));
		CommandList->MapAction(Commands.GetEditCommand(),   FExecuteAction::CreateRaw(this, &FSoundDashboardViewFactory::OpenSoundAsset));
#endif // WITH_EDITOR

		// @TODO UE-250399: Hide category pending to implement
		//CommandList->MapAction(Commands.GetHideCommand(), FExecuteAction::CreateRaw(this, &FSoundDashboardViewFactory::HideSound));
	}

#if WITH_EDITOR
	TSharedRef<SWidget> FSoundDashboardViewFactory::MakeMuteSoloWidget()
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		const auto CreateButtonContentWidget = [](const FName& InIconName = FName(), const FText& InLabel = FText::GetEmpty(), const FName& InTextStyle = TEXT("ButtonText"))
        {
        	TSharedRef<SHorizontalBox> ButtonContainerWidget = SNew(SHorizontalBox);

			// Button icon (optional)
        	if (!InIconName.IsNone())
        	{
				ButtonContainerWidget->AddSlot()
	        	.AutoWidth()
	            .VAlign(VAlign_Center)
	            [
	                SNew(SImage)
	                .ColorAndOpacity(FSlateColor::UseForeground())
	                .Image(FSlateStyle::Get().GetBrush(InIconName))
	            ];
        	}

			// Button text (optional)
        	if (!InLabel.IsEmpty())
        	{
				const float LeftPadding = InIconName.IsNone() ? 0.0f : 4.0f;

				ButtonContainerWidget->AddSlot()
        		.VAlign(VAlign_Center)
	            .Padding(LeftPadding, 0.0f, 0.0f, 0.0f)
	            .AutoWidth()
	            [
	                SNew(STextBlock)
	                .TextStyle(&FSlateStyle::Get().GetWidgetStyle<FTextBlockStyle>(InTextStyle))
	                .Justification(ETextJustify::Center)
	                .Text(InLabel)
	            ];
        	}

        	return SNew(SBox)
				.HeightOverride(16.0f)
				[
					ButtonContainerWidget
				];
        };

		return SNew(SHorizontalBox)
			// Mute button
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.0f, 6.0f)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
				.OnClicked_Lambda([this]()
				{
					if (FilteredEntriesListView.IsValid())
					{
						ToggleMuteSoloEntries(FilteredEntriesListView->GetSelectedItems(), EMuteSoloMode::Mute);
					}

					return FReply::Handled();
				})
				[
					CreateButtonContentWidget("AudioInsights.Icon.SoundDashboard.Mute", LOCTEXT("SoundDashboard_MuteButtonText", "Mute Selected"), "SmallButtonText")
				]
			]
			// Solo button
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.0f, 6.0f)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
				.OnClicked_Lambda([this]()
				{
					if (FilteredEntriesListView.IsValid())
					{
						ToggleMuteSoloEntries(FilteredEntriesListView->GetSelectedItems(), EMuteSoloMode::Solo);
					}

					return FReply::Handled();
				})
				[
					CreateButtonContentWidget("AudioInsights.Icon.SoundDashboard.Solo", LOCTEXT("SoundDashboard_SoloButtonText", "Solo Selected"), "SmallButtonText")
				]
			];
	}
#endif // WITH_EDITOR

	TSharedPtr<SWidget> FSoundDashboardViewFactory::GetFilterBarWidget()
	{
		if (!SoundsFilterBar.IsValid())
		{
			const TSharedPtr<FFilterCategory> FilterCategory = MakeShared<FFilterCategory>(LOCTEXT("SoundDashboard_Filter_CategoryText", "Filters"), LOCTEXT("CurveFiltersToolTip", "Filters what kind of sounds types can be displayed."));
			
			TArray<TSharedRef<FFilterBase<ESoundDashboardFilterFlags>>> Filters{
				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::MetaSound,
				"MetaSound",
				LOCTEXT("SoundDashboard_Filter_MetaSoundNameText", "MetaSound"),
				"AudioInsights.Icon.SoundDashboard.MetaSound",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.MetaSoundColor"),
				FilterCategory),

				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::SoundCue,
				"SoundCue",
				LOCTEXT("SoundDashboard_Filter_SoundCueNameText", "Sound Cue"),
				"AudioInsights.Icon.SoundDashboard.SoundCue",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.SoundCueColor"),
				FilterCategory),

				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::ProceduralSource,
				"ProceduralSource",
				LOCTEXT("SoundDashboard_Filter_ProceduralSourceNameText", "Procedural Source"),
				"AudioInsights.Icon.SoundDashboard.ProceduralSource",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.ProceduralSourceColor"),
				FilterCategory),

				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::SoundWave,
				"SoundWave",
				LOCTEXT("SoundDashboard_Filter_SoundWaveNameText", "Sound Wave"),
				"AudioInsights.Icon.SoundDashboard.SoundWave",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.SoundWaveColor"),
				FilterCategory),

				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::SoundCueTemplate,
				"SoundCueTemplate",
				LOCTEXT("SoundDashboard_Filter_SoundCueTemplateNameText", "Sound Cue Template"),
				"AudioInsights.Icon.SoundDashboard.SoundCue",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.SoundCueTemplateColor"),
				FilterCategory),

				MakeShared<FSoundDashboardFilter>(
				ESoundDashboardFilterFlags::Pinned,
				"Pinned",
				LOCTEXT("SoundDashboard_Filter_PinnedNameText", "Pinned"),
				"AudioInsights.Icon.SoundDashboard.Pin",
				FText::GetEmpty(),
				FSlateStyle::Get().GetColor("SoundDashboard.PinnedColor"),
				FilterCategory),

				// @TODO UE-250399: Hide category pending to implement
				//MakeShared<FSoundDashboardFilter>(
				//ESoundDashboardFilterFlags::Hidden,
				//"Hidden",
				//LOCTEXT("SoundDashboard_Filter_HiddenNameText", "Hidden"),
				//"AudioInsights.Icon.SoundDashboard.Hide",
				//FText::GetEmpty(),
				//FSlateStyle::Get().GetColor("SoundDashboard.HiddenColor"),
				//FilterCategory)
			};

			SAssignNew(SoundsFilterBar, SAudioFilterBar<ESoundDashboardFilterFlags>)
			.CustomFilters(Filters)
			.OnFilterChanged_Lambda([this, Filters]()
			{
				SelectedFilterFlags = ESoundDashboardFilterFlags::None;

				for(const TSharedRef<FFilterBase<ESoundDashboardFilterFlags>>& Filter : Filters)
				{
					TSharedRef<FSoundDashboardFilter> SoundDashboardFilter = StaticCastSharedRef<FSoundDashboardFilter>(Filter);

					if(SoundDashboardFilter->IsActive())
					{
						SelectedFilterFlags |= SoundDashboardFilter->GetFlags();
					}
				}

				UpdateFilterReason = EProcessReason::FilterUpdated;
			});
		}

		return SoundsFilterBar;
	}

	TSharedPtr<SWidget> FSoundDashboardViewFactory::GetFilterBarButtonWidget()
	{
		if (!SoundsFilterBarButton.IsValid())
		{
			if (!SoundsFilterBar.IsValid())
			{
				GetFilterBarWidget();
			}

			SoundsFilterBarButton = SBasicFilterBar<ESoundDashboardFilterFlags>::MakeAddFilterButton(StaticCastSharedPtr<SAudioFilterBar<ESoundDashboardFilterFlags>>(SoundsFilterBar).ToSharedRef()).ToSharedPtr();
		}

		return SoundsFilterBarButton;
	}

	TSharedRef<SWidget> FSoundDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		return SNew(SVerticalBox)
#if WITH_EDITOR
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				MakeMuteSoloWidget()
			]
#endif // WITH_EDITOR
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				FTraceTreeDashboardViewFactory::MakeWidget(OwnerTab, SpawnTabArgs)
			];
	}

	TSharedRef<SWidget> FSoundDashboardViewFactory::GenerateWidgetForRootColumn(const TSharedRef<FTraceTreeDashboardViewFactory::SRowWidget>& InRowWidget, const TSharedRef<IDashboardDataTreeViewEntry>& InRowData, const FName& InColumn, const FText& InValueText)
	{
		const FColumnData& ColumnData = GetColumns()[InColumn];

		if (InColumn == "Name")
		{
			const FName IconName = ColumnData.GetIconName.IsSet() ? ColumnData.GetIconName(InRowData.Get()) : NAME_None;

			// Custom color for root item icons
			const auto GetIconColor = [](const TSharedPtr<IDashboardDataTreeViewEntry>& InEntry)
			{
				const FSoundDashboardEntry& SoundDashboardEntry = FSoundDashboardViewFactoryPrivate::CastEntry(*InEntry.Get());

				switch (SoundDashboardEntry.EntryType)
				{
				case ESoundDashboardEntryType::MetaSound:
					return FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.MetaSoundColor"));

				case ESoundDashboardEntryType::SoundCue:
					return FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.SoundCueColor"));

				case ESoundDashboardEntryType::ProceduralSource:
					return FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.ProceduralSourceColor"));

				case ESoundDashboardEntryType::SoundWave:
					return FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.SoundWaveColor"));

				case ESoundDashboardEntryType::SoundCueTemplate:
					return FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.SoundCueTemplateColor"));

				case ESoundDashboardEntryType::None:
				default:
					return FSlateColor(FColor::White);
				}
			};

			return SNew(SHorizontalBox)
				// Tree expander arrow
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SExpanderArrow, InRowWidget)
				]
				// Icon
				+ SHorizontalBox::Slot()
				.Padding(IconName != NAME_None ? 2.0f : 0.0f, 2.0f)
				.AutoWidth()
				[
					IconName != NAME_None 
						? SNew(SImage).ColorAndOpacity(GetIconColor(InRowData)).Image(FSlateStyle::Get().GetBrush(IconName)) 
						: SNullWidget::NullWidget
				]
				// Text
				+ SHorizontalBox::Slot()
				.Padding(IconName != NAME_None ? 10.0f : 0.0f, 2.0f, 0.0f, 2.0f)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Font(FCoreStyle::Get().GetFontStyle("BoldFont"))
					.Text(InValueText)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
				// Number of children text
				+ SHorizontalBox::Slot()
				.Padding(6.0f, 2.0f, 0.0f, 2.0f)
				.AutoWidth()
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor(FColor::White.WithAlpha(128)))
					.Text_Lambda([InRowData]()
					{
						const uint32 TotalNumChildren = Algo::Accumulate(InRowData->Children, 0,
							[](uint32 Accum, TSharedPtr<IDashboardDataTreeViewEntry> InChild)
							{
								if (InChild.IsValid())
								{
									const FSoundDashboardEntry& SoundDashboardEntry = FSoundDashboardViewFactoryPrivate::CastEntry(*InChild.Get());

									if (SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT)
									{
										const int32 NumNestedChildren = InChild->Children.Num();
										return Accum + (NumNestedChildren > 0 ? NumNestedChildren : 1);
									}
								}

								return Accum;
							});

						return FText::FromString("(" + FString::FromInt(TotalNumChildren) + ")");
					})
				];
		}

		return SNullWidget::NullWidget;
	}

	bool FSoundDashboardViewFactory::IsRootItem(const TSharedRef<IDashboardDataTreeViewEntry>& InEntry) const
	{
		return FilteredEntriesListView.IsValid() && FilteredEntriesListView->GetRootItems().Contains(InEntry);
	}

	bool FSoundDashboardViewFactory::EntryCanHaveChildren(const TSharedRef<IDashboardDataTreeViewEntry>& InEntry) const
	{
		const FSoundDashboardEntry& SoundEntry = FSoundDashboardViewFactoryPrivate::CastEntry(*InEntry);

		const bool bIsSoundCueType = SoundEntry.EntryType == ESoundDashboardEntryType::SoundCue || SoundEntry.EntryType == ESoundDashboardEntryType::SoundCueTemplate;

		return IsRootItem(InEntry) || bIsSoundCueType;
	}

	TSharedRef<SWidget> FSoundDashboardViewFactory::GenerateWidgetForColumn(const TSharedRef<FTraceTreeDashboardViewFactory::SRowWidget>& InRowWidget, const TSharedRef<IDashboardDataTreeViewEntry>& InRowData, const FName& InColumn)
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		const FColumnData& ColumnData = GetColumns()[InColumn];

		const FText ValueText  = ColumnData.GetDisplayValue.IsSet() ? ColumnData.GetDisplayValue(InRowData.Get()) : FText::GetEmpty();
		const FName& ValueIcon = ColumnData.GetIconName.IsSet() ? ColumnData.GetIconName(InRowData.Get()) : NAME_None;

		if (ValueText.IsEmpty() && ValueIcon.IsNone())
		{
			return SNullWidget::NullWidget;
		}

#if WITH_EDITOR
		if (InColumn == "Mute")
		{
			return CreateMuteSoloButton(InRowData, InColumn, 
				[this](const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& InEntries)
				{
					ToggleMuteSoloEntries(InEntries, EMuteSoloMode::Mute);
				},
				[](const IDashboardDataTreeViewEntry& InEntry, const bool bInCheckChildren)
				{
					return IsMuteSolo(InEntry, bInCheckChildren, EMuteSoloMode::Mute);
				});
		}
		else if (InColumn == "Solo")
		{
			return CreateMuteSoloButton(InRowData, InColumn, 
				[this](const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& InEntries)
				{
					ToggleMuteSoloEntries(InEntries, EMuteSoloMode::Solo);
				}, 
				[](const IDashboardDataTreeViewEntry& InEntry, const bool bInCheckChildren)
				{
					return IsMuteSolo(InEntry, bInCheckChildren, EMuteSoloMode::Solo);
				});
		}
		else
#endif // WITH_EDITOR
		{
			if (IsRootItem(InRowData))
			{
				return GenerateWidgetForRootColumn(InRowWidget, InRowData, InColumn, ValueText);
			}

			return SNew(SHorizontalBox)
				// Tree expander arrow (only for Name column)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					InColumn == "Name" ? SNew(SExpanderArrow, InRowWidget) : SNullWidget::NullWidget
				]
				// Icon (optional)
				+ SHorizontalBox::Slot()
				.Padding(2.0f, 2.0f, 2.0f, 2.0f)
				.AutoWidth()
				[
					SNew(SImage)
					.Image_Lambda([this, InRowData, InColumn]()
					{
						const FColumnData& ColumnData = GetColumns()[InColumn];
						const FName IconName = ColumnData.GetIconName.IsSet() ? ColumnData.GetIconName(InRowData.Get()) : NAME_None;
						
						return IconName != NAME_None ? FSlateStyle::Get().GetBrush(IconName) : nullptr;
					})
					.ColorAndOpacity_Lambda([this, InRowData, InColumn]()
					{
						const FColumnData& ColumnData = GetColumns()[InColumn];
						const FSlateColor TextColor = ColumnData.GetTextColorValue.IsSet() ? ColumnData.GetTextColorValue(InRowData.Get()) : FSlateColor::UseForeground();
						
						return TextColor;
					})
				]
				// Text (optional)
				+ SHorizontalBox::Slot()
				.Padding(10.0f, 2.0f, 2.0f, 2.0f)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text_Lambda([this, InRowData, InColumn]()
					{
						const FColumnData& ColumnData = GetColumns()[InColumn];
						const FText ValueText = ColumnData.GetDisplayValue.IsSet() ? ColumnData.GetDisplayValue(InRowData.Get()) : FText::GetEmpty();

						return ValueText;
					})
					.ColorAndOpacity_Lambda([this, InRowData, InColumn]()
					{
						const FColumnData& ColumnData = GetColumns()[InColumn];
						const FSlateColor TextColor = ColumnData.GetTextColorValue.IsSet() ? ColumnData.GetTextColorValue(InRowData.Get()) : FSlateColor::UseForeground();

						return TextColor;
					})
				]
				// Number of children text (if it is not leaf item)
				+ SHorizontalBox::Slot()
				.Padding(6.0f, 2.0f, 0.0f, 2.0f)
				.AutoWidth()
				[
					InColumn == "Name" && !InRowData->Children.IsEmpty()
						? SNew(STextBlock)
						  .ColorAndOpacity(FSlateColor(FColor::White.WithAlpha(128)))
						  .Text_Lambda([InRowData]()
						  {
							  return FText::FromString("(" + FString::FromInt(InRowData->Children.Num()) + ")");
						  })
						: SNullWidget::NullWidget
				];
		}
	}

	TSharedRef<ITableRow> FSoundDashboardViewFactory::OnGenerateRow(TSharedPtr<IDashboardDataTreeViewEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(SRowWidget, OwnerTable, Item, AsShared())
			.Visibility_Lambda([Item]()
			{
				const FSoundDashboardEntry& SoundCategoryEntry = FSoundDashboardViewFactoryPrivate::CastEntry(*Item);

				return SoundCategoryEntry.bIsVisible ? EVisibility::Visible : EVisibility::Hidden; 
			});
	}

	void FSoundDashboardViewFactory::ProcessEntries(FTraceTreeDashboardViewFactory::EProcessReason InReason)
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		// Filter by category
		FTraceTreeDashboardViewFactory::FilterEntries<FSoundTraceProvider>([this](const IDashboardDataTreeViewEntry& InEntry)
		{
			const bool bAllCategoryFiltersEnabled = SelectedFilterFlags == ESoundDashboardFilterFlags::None || EnumHasAllFlags(SelectedFilterFlags, FSoundDashboardViewFactoryPrivate::AllFilterFlags);
			if (bAllCategoryFiltersEnabled)
			{
				return true;
			}

			const FSoundDashboardEntry& SoundCategoryEntry = FSoundDashboardViewFactoryPrivate::CastEntry(InEntry);

			switch (SoundCategoryEntry.EntryType)
			{
				case ESoundDashboardEntryType::MetaSound:
					return EnumHasAnyFlags(SelectedFilterFlags, ESoundDashboardFilterFlags::MetaSound);
				case ESoundDashboardEntryType::SoundCue:
					return EnumHasAnyFlags(SelectedFilterFlags, ESoundDashboardFilterFlags::SoundCue);
				case ESoundDashboardEntryType::ProceduralSource:
					return EnumHasAnyFlags(SelectedFilterFlags, ESoundDashboardFilterFlags::ProceduralSource);
				case ESoundDashboardEntryType::SoundWave:
					return EnumHasAnyFlags(SelectedFilterFlags, ESoundDashboardFilterFlags::SoundWave);
				case ESoundDashboardEntryType::SoundCueTemplate:
					return EnumHasAnyFlags(SelectedFilterFlags, ESoundDashboardFilterFlags::SoundCueTemplate);
				default:
					break;
			}

			return false;
		});

		// Filter by text
		const FString FilterString = GetSearchFilterText().ToString();
		const bool bFilterHasText  = !FilterString.IsEmpty();

		for (const TSharedPtr<IDashboardDataTreeViewEntry>& CategoryEntry : DataViewEntries)
		{
			if (!CategoryEntry.IsValid())
			{
				continue;
			}

			for (const TSharedPtr<IDashboardDataTreeViewEntry>& Entry : CategoryEntry->Children)
			{
				if (Entry.IsValid())
				{
					if (bFilterHasText)
					{
						SetFilteredVisibility(*Entry, FilterString);
					}
					else
					{
						ResetVisibility(*Entry);
					}
				}
			}
		}
	}

	TSharedPtr<SWidget> FSoundDashboardViewFactory::OnConstructContextMenu()
	{
		// Skip right click for root items
		if (FilteredEntriesListView.IsValid() && FilteredEntriesListView->GetSelectedItems().Num() == 1)
		{
			const TSharedPtr<IDashboardDataTreeViewEntry> SelectedEntry = FilteredEntriesListView->GetSelectedItems()[0];
			if (IsRootItem(SelectedEntry.ToSharedRef()))
			{
				return SNullWidget::NullWidget;
			}
		}

		const FSoundDashboardCommands& Commands = FSoundDashboardCommands::Get();

		constexpr bool bShouldCloseWindowAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, CommandList);

		MenuBuilder.BeginSection("SoundDashboardActions", LOCTEXT("SoundDashboard_Actions_HeaderText", "Sound Options"));

		{
			MenuBuilder.AddMenuEntry(Commands.GetPinCommand(), NAME_None, TAttribute<FText>(), TAttribute<FText>(), FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Pin"));
#if WITH_EDITOR
			MenuBuilder.AddMenuEntry(Commands.GetBrowseCommand(), NAME_None, TAttribute<FText>(), TAttribute<FText>(), FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Browse"));
			MenuBuilder.AddMenuEntry(Commands.GetEditCommand(),   NAME_None, TAttribute<FText>(), TAttribute<FText>(), FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Edit"));
#endif // WITH_EDITOR

			// @TODO UE-250399: Hide category pending to implement
			//MenuBuilder.AddMenuEntry(Commands.GetHideCommand(), NAME_None, TAttribute<FText>(), TAttribute<FText>(), FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Hide"));
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	const TMap<FName, FTraceTreeDashboardViewFactory::FHeaderRowColumnData>& FSoundDashboardViewFactory::GetHeaderRowColumns() const
	{
		static const TMap<FName, FTraceTreeDashboardViewFactory::FHeaderRowColumnData> HeaderRowColumnData =
		{
#if WITH_EDITOR
			{
				"Mute",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_MuteColumnDisplayName", "Mute"),
					.IconName         = "AudioInsights.Icon.SoundDashboard.Mute",
					.bShowDisplayName = false,
					.bDefaultHidden   = false,
					.FillWidth        = 0.05f,
					.Alignment        = EHorizontalAlignment::HAlign_Center
				}
			},
			{
				"Solo",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_SoloColumnDisplayName", "Solo"),
					.IconName         = "AudioInsights.Icon.SoundDashboard.Solo",
					.bShowDisplayName = false,
					.bDefaultHidden   = false,
					.FillWidth        = 0.05f,
					.Alignment        = EHorizontalAlignment::HAlign_Center
				}
			},
#endif
			{
				"Name",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_NameColumnDisplayName", "Name"),
					.IconName         = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden   = false,
					.FillWidth        = 0.5f,
					.Alignment        = EHorizontalAlignment::HAlign_Left
				}
			},
			{
				"Priority",
				{
					.DisplayName	  = LOCTEXT("SoundDashboard_PriorityColumnDisplayName", "Priority"),
					.IconName		  = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden	  = false,
					.FillWidth		  = 0.08f,
					.Alignment		  = EHorizontalAlignment::HAlign_Left
				}
			},
			{
				"Distance",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_DistanceColumnDisplayName", "Distance"),
					.IconName         = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden   = false,
					.FillWidth        = 0.1f,
					.Alignment        = EHorizontalAlignment::HAlign_Left
				}
			},
			{
				"Amplitude",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_AmplitudeColumnDisplayName", "Amp (Peak)"),
					.IconName         = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden   = false,
					.FillWidth        = 0.12f,
					.Alignment        = EHorizontalAlignment::HAlign_Left
				}
			},
			{
				"Volume",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_VolumeColumnDisplayName", "Volume"),
					.IconName         = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden   = false,
					.FillWidth        = 0.1f,
					.Alignment        = EHorizontalAlignment::HAlign_Left
				}
			},
			{
				"Pitch",
				{
					.DisplayName      = LOCTEXT("SoundDashboard_PitchColumnDisplayName", "Pitch"),
					.IconName         = NAME_None,
					.bShowDisplayName = true,
					.bDefaultHidden   = false,
					.FillWidth        = 0.1f,
					.Alignment        = EHorizontalAlignment::HAlign_Left
				}
			}
		};

		return HeaderRowColumnData;
	}

	const TMap<FName, FTraceTreeDashboardViewFactory::FColumnData>& FSoundDashboardViewFactory::GetColumns() const
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		static const TMap<FName, FTraceTreeDashboardViewFactory::FColumnData> ColumnData =
		{
#if WITH_EDITOR
			{
				"Mute",
				{
					.GetIconName = [this](const IDashboardDataTreeViewEntry& InData)
					{
						return "AudioInsights.Icon.SoundDashboard.Mute";
					}
				}
			},
			{
				"Solo",
				{
					.GetIconName = [this](const IDashboardDataTreeViewEntry& InData)
					{
						return "AudioInsights.Icon.SoundDashboard.Solo";
					}
				}
			},
#endif
			{
				"Name",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);

						return SoundDashboardEntry.GetDisplayName();
					},
					.GetIconName = [this](const IDashboardDataTreeViewEntry& InData) -> FName
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);

						switch (SoundDashboardEntry.EntryType)
						{
							case ESoundDashboardEntryType::MetaSound:
								return FName("AudioInsights.Icon.SoundDashboard.MetaSound");
							case ESoundDashboardEntryType::SoundCue:
								return FName("AudioInsights.Icon.SoundDashboard.SoundCue");
							case ESoundDashboardEntryType::ProceduralSource:
								return FName("AudioInsights.Icon.SoundDashboard.ProceduralSource");
							case ESoundDashboardEntryType::SoundWave:
								return FName("AudioInsights.Icon.SoundDashboard.SoundWave");
							case ESoundDashboardEntryType::SoundCueTemplate:
								return FName("AudioInsights.Icon.SoundDashboard.SoundCue");
							case ESoundDashboardEntryType::None:
							default:
								break;
						}

						return NAME_None;
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			},
			{
				"Priority",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						if (SoundDashboardEntry.Children.Num() > 0)
						{
							return FText();
						}

						const ::Audio::TCircularAudioBuffer<FDataPoint>& PriorityDataPoints = SoundDashboardEntry.PriorityDataPoints;
						const float PriorityValue = GetLastEntryArrayValue(PriorityDataPoints);

						// Max priority as defined in SoundWave.cpp
						static constexpr float VolumeWeightedMaxPriority = TNumericLimits<float>::Max() / MAX_VOLUME;

						if (PriorityValue >= VolumeWeightedMaxPriority)
						{
							return LOCTEXT("AudioDashboard_Sounds_Max", "MAX");
						}
						else
						{
							return FText::AsNumber(GetLastEntryArrayValue(PriorityDataPoints), FSlateStyle::Get().GetAmpFloatFormat());
						}
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			},
			{
				"Distance",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						if (SoundDashboardEntry.Children.Num() > 0)
						{
							return FText();
						}

						const ::Audio::TCircularAudioBuffer<FDataPoint>& DistanceDataPoints = SoundDashboardEntry.DistanceDataPoints;
						return FText::AsNumber(GetLastEntryArrayValue(DistanceDataPoints), FSlateStyle::Get().GetDefaultFloatFormat());
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			},
			{
				"Amplitude",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						if (SoundDashboardEntry.Children.Num() > 0)
						{
							return FText();
						}

						const ::Audio::TCircularAudioBuffer<FDataPoint>& AmplitudeDataPoints = SoundDashboardEntry.AmplitudeDataPoints;
						return FText::AsNumber(GetLastEntryArrayValue(AmplitudeDataPoints), FSlateStyle::Get().GetAmpFloatFormat());
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			},
			{
				"Volume",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						if (SoundDashboardEntry.Children.Num() > 0)
						{
							return FText();
						}

						const ::Audio::TCircularAudioBuffer<FDataPoint>& VolumeDataPoints = SoundDashboardEntry.VolumeDataPoints;
						return FText::AsNumber(GetLastEntryArrayValue(VolumeDataPoints), FSlateStyle::Get().GetAmpFloatFormat());
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			},
			{
				"Pitch",
				{
					.GetDisplayValue = [](const IDashboardDataTreeViewEntry& InData)
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						if (SoundDashboardEntry.Children.Num() > 0)
						{
							return FText();
						}

						const ::Audio::TCircularAudioBuffer<FDataPoint>& PitchDataPoints = SoundDashboardEntry.PitchDataPoints;
						return FText::AsNumber(GetLastEntryArrayValue(PitchDataPoints), FSlateStyle::Get().GetPitchFloatFormat());
					},
					.GetTextColorValue = [](const IDashboardDataTreeViewEntry& InData) -> FSlateColor
					{
						const FSoundDashboardEntry& SoundDashboardEntry = CastEntry(InData);
						return SoundDashboardEntry.TimeoutTimestamp == INVALID_TIMEOUT ? FSlateColor::UseForeground()
																					   : FSlateColor(FSlateStyle::Get().GetColor("SoundDashboard.TimingOutTextColor"));
					}
				}
			}
		};

		return ColumnData;
	}

	void FSoundDashboardViewFactory::SortTable()
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		if (SortByColumn == "Name")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return AData.GetDisplayName().CompareToCaseIgnored(BData.GetDisplayName()) < 0;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return BData.GetDisplayName().CompareToCaseIgnored(AData.GetDisplayName()) < 0;
				});
			}
		}
		else if (SortByColumn == "Priority")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(AData.PriorityDataPoints) < GetLastEntryArrayValue(BData.PriorityDataPoints);
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(BData.PriorityDataPoints) < GetLastEntryArrayValue(AData.PriorityDataPoints);
				});
			}
		}
		else if (SortByColumn == "Distance")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(AData.DistanceDataPoints) < GetLastEntryArrayValue(BData.DistanceDataPoints);
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(BData.DistanceDataPoints) < GetLastEntryArrayValue(AData.DistanceDataPoints);
				});
			}
		}
		else if (SortByColumn == "Amplitude")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(AData.AmplitudeDataPoints) < GetLastEntryArrayValue(BData.AmplitudeDataPoints);
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(BData.AmplitudeDataPoints) < GetLastEntryArrayValue(AData.AmplitudeDataPoints);
				});
			}
		}
		else if (SortByColumn == "Volume")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(AData.VolumeDataPoints) < GetLastEntryArrayValue(BData.VolumeDataPoints);
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(BData.VolumeDataPoints) < GetLastEntryArrayValue(AData.VolumeDataPoints);
				});
			}
		}
		else if (SortByColumn == "Pitch")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(AData.PitchDataPoints) < GetLastEntryArrayValue(BData.PitchDataPoints);
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataTreeViewEntry>& A, const TSharedPtr<IDashboardDataTreeViewEntry>& B)
				{
					const FSoundDashboardEntry& AData = CastEntry(*A.Get());
					const FSoundDashboardEntry& BData = CastEntry(*B.Get());

					return GetLastEntryArrayValue(BData.PitchDataPoints) < GetLastEntryArrayValue(AData.PitchDataPoints);
				});
			}
		}
	}

#if WITH_EDITOR
	TSharedRef<SWidget> FSoundDashboardViewFactory::CreateMuteSoloButton(const TSharedRef<IDashboardDataTreeViewEntry>& InRowData, 
		const FName& InColumn, 
		TFunction<void(const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>&)> MuteSoloToggleFunc, 
		TFunctionRef<bool(const IDashboardDataTreeViewEntry&, const bool)> IsMuteSoloFunc)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.HAlign(EHorizontalAlignment::HAlign_Center)
				.Style(&FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("SoundDashboard.MuteSoloButton"))
				.IsChecked(ECheckBoxState::Unchecked)
				.OnCheckStateChanged_Lambda([InRowData, MuteSoloToggleFunc](ECheckBoxState NewState)
				{
					MuteSoloToggleFunc({ InRowData });
				})
				[
					SNew(SImage)
					.Image_Lambda([this, InRowData, InColumn, IsMuteSoloFunc]()
					{
						const FColumnData& ColumnData = GetColumns()[InColumn];
						const FName IconName = IsMuteSoloFunc(*InRowData, EntryCanHaveChildren(InRowData) /*bInCheckChildren*/) && ColumnData.GetIconName.IsSet() ? ColumnData.GetIconName(InRowData.Get()) : "AudioInsights.Icon.SoundDashboard.Transparent";

						return FSlateStyle::Get().GetBrush(IconName);
					})
				]
			];
	}

	void FSoundDashboardViewFactory::ToggleMuteSoloEntries(const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& InEntries, const EMuteSoloMode InMuteSoloMode)
	{
		using namespace FSoundDashboardViewFactoryPrivate;

		for (const TSharedPtr<IDashboardDataTreeViewEntry>& Entry : InEntries)
		{
			if (!Entry.IsValid())
			{
				continue;
			}

			if (EntryCanHaveChildren(Entry.ToSharedRef()))
			{
				const bool bAreChildrenMuteSolo = FSoundDashboardViewFactoryPrivate::IsMuteSolo(*Entry, true /*bInCheckChildren*/, InMuteSoloMode);

				for (const TSharedPtr<IDashboardDataTreeViewEntry>& ChildEntry : Entry->Children)
				{
					if (Entry.IsValid())
					{
						FSoundDashboardViewFactoryPrivate::SetMuteSolo(*ChildEntry, InMuteSoloMode, !bAreChildrenMuteSolo);
					}
				}
			}
			else
			{
				FSoundDashboardViewFactoryPrivate::ToggleMuteSolo(*Entry, InMuteSoloMode);
			}
		}
	}

	TArray<TObjectPtr<UObject>> FSoundDashboardViewFactory::GetSelectedEditableAssets() const
	{
		TArray<TObjectPtr<UObject>> Objects;

		if (!FilteredEntriesListView.IsValid())
		{
			return Objects;
		}

		const TArray<TSharedPtr<IDashboardDataTreeViewEntry>> SelectedItems = FilteredEntriesListView->GetSelectedItems();

		Algo::TransformIf(SelectedItems, Objects,
			[](const TSharedPtr<IDashboardDataTreeViewEntry>& SelectedItem)
			{
				if (SelectedItem.IsValid())
				{
					IObjectTreeDashboardEntry& RowData = *StaticCastSharedPtr<IObjectTreeDashboardEntry>(SelectedItem).Get();

					if (TObjectPtr<UObject> Object = RowData.GetObject())
					{
						return Object->IsAsset();
					}
				}

				return false;
			},
			[](const TSharedPtr<IDashboardDataTreeViewEntry>& SelectedItem) -> TObjectPtr<UObject>
			{
				if (SelectedItem.IsValid())
				{
					IObjectTreeDashboardEntry& RowData = *StaticCastSharedPtr<IObjectTreeDashboardEntry>(SelectedItem).Get();
					return RowData.GetObject();
				}

				return nullptr;
			}
		);

		return Objects;
	}
#endif // WITH_EDITOR

	void FSoundDashboardViewFactory::PinSound()
	{
		// @TODO UE-220744: pending to implement
	}

#if WITH_EDITOR
	void FSoundDashboardViewFactory::BrowseSoundAsset() const
	{
		if (GEditor)
		{
			TArray<UObject*> EditableAssets = GetSelectedEditableAssets();
			GEditor->SyncBrowserToObjects(EditableAssets);
		}
	}

	void FSoundDashboardViewFactory::OpenSoundAsset() const
	{
		if (GEditor && FilteredEntriesListView.IsValid())
		{
			TArray<UObject*> Objects = GetSelectedEditableAssets();
			if (UAssetEditorSubsystem* AssetSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
			{
				AssetSubsystem->OpenEditorForAssets(Objects);
			}
		}
	}
#endif // WITH_EDITOR

	// @TODO UE-250399: Hide category pending to implement
	//void FSoundDashboardViewFactory::HideSound()
	//{
	//
	//}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
