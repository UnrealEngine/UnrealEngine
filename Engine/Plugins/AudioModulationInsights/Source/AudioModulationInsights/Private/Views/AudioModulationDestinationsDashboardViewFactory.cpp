// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationDestinationsDashboardViewFactory.h"

#include "AudioInsightsStyle.h"
#include "AudioInsightsTraceModule.h"
#include "AudioInsightsTraceProviderBase.h"
#include "AudioInsightsUtils.h"
#include "AudioModulationInsightsStyle.h"
#include "DSP/Dsp.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Views/ITypedTableView.h"
#include "IAudioInsightsModule.h"
#include "Internationalization/Text.h"
#include "Providers/AudioModulationDestinationTraceProvider.h"
#include "Providers/AudioModulationTraceProvider.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITOR
#include "Views/AssetEditorContextMenuHelper.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioModulationInsights"

namespace AudioModulationInsights
{
	namespace ModulationDestinationsPrivate
	{
		bool IsEllipsisColumn(const FName& InColumnId)
		{
			using namespace ModulationDestinationColumnNames;

			return InColumnId == ModulationDestinationAssetColumnName
				|| InColumnId == ModulationDestinationTypeColumnName
				|| InColumnId == ModulationDestinationColumnName;
		}
	} // namespace ModulationDestinationsPrivate

	FAudioModulationDestinationsDashboardViewFactory::FAudioModulationDestinationsDashboardViewFactory()
	{
		IAudioInsightsModule& InsightsModule = IAudioInsightsModule::GetChecked();
		IAudioInsightsTraceModule& InsightsTraceModule = InsightsModule.GetTraceModule();

		AudioModulationDestinationProvider = MakeShared<FAudioModulationDestinationTraceProvider>();
		ensure(AudioModulationDestinationProvider.IsValid());

		InsightsTraceModule.AddTraceProvider(StaticCastSharedPtr<UE::Audio::Insights::FTraceProviderBase>(AudioModulationDestinationProvider));

		Providers =
		{
			AudioModulationDestinationProvider
		};
	}

	FName FAudioModulationDestinationsDashboardViewFactory::GetName() const
	{
		return "ModulationDestinations";
	};

	FText FAudioModulationDestinationsDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioInsights_AudioModulationDestinations_DisplayName", "Modulation Destinations");
	};

	FSlateIcon FAudioModulationDestinationsDashboardViewFactory::GetIcon() const
	{
		return FAudioModulationInsightsStyle::Get().CreateIcon("ControlBusMix");
	};

	UE::Audio::Insights::EDefaultDashboardTabStack FAudioModulationDestinationsDashboardViewFactory::GetDefaultTabStack() const
	{
		return UE::Audio::Insights::EDefaultDashboardTabStack::Analysis;
	};

	void FAudioModulationDestinationsDashboardViewFactory::ProcessEntries(UE::Audio::Insights::FTraceTableDashboardViewFactory::EProcessReason InReason)
	{
		const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();
		if (!WatchedEntry.IsValid())
		{
			DataViewEntries.Reset();
			return;
		}

		const FString FilterString = GetSearchFilterText().ToString();
		const FAudioModulationDestinationSearchFields SearchFields = SearchFieldsMenu.IsValid() ? SearchFieldsMenu->GetSettings() : FAudioModulationDestinationSearchFields();

		// When no fields are selected there is nothing to match against, so don't filter anything out
		const bool bSearchFieldsActive = !SearchFieldsMenu.IsValid() || SearchFieldsMenu->AreAnyFieldsEnabled();

		FilterEntries<FAudioModulationDestinationTraceProvider>([&FilterString, &SearchFields, bSearchFieldsActive](const UE::Audio::Insights::IDashboardDataViewEntry& InEntry)
		{
			if (!bSearchFieldsActive)
			{
				return true;
			}

			const FAudioModulationDestinationDashboardEntry& DestinationEntry = FAudioModulationDestinationDashboardEntry::CastEntry(InEntry);

			if (SearchFields.bAsset && DestinationEntry.DisplayName.Contains(FilterString))
			{
				return true;
			}
			if (SearchFields.bDestination && DestinationEntry.DestinationName.Contains(FilterString))
			{
				return true;
			}

			return false;
		});

		// Note: FilterEntries skips its predicate when the search text is empty, so the watched modulator filter must be applied as a post pass
		// A row matches when it references any modulator the watched modulator contributes to (the watched modulator itself is always in ReachableModulators)
		DataViewEntries.RemoveAll([this](const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& InEntry)
		{
			if (!InEntry.IsValid())
			{
				return true;
			}

			const FAudioModulationDestinationDashboardEntry& DestinationEntry = FAudioModulationDestinationDashboardEntry::CastEntry(*InEntry);

			for (const FModulatorId ModulatorId : DestinationEntry.ModulatorIds)
			{
				if (ReachableModulators.Contains(ModulatorId))
				{
					return false;
				}
			}

			return true;
		});
	}

	TSharedRef<SWidget> FAudioModulationDestinationsDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		TSharedRef<SWidget> TableDashboardWidget = UE::Audio::Insights::FTraceTableDashboardViewFactory::MakeWidget(OwnerTab, SpawnTabArgs);

		if (FilteredEntriesListView.IsValid())
		{
			FilteredEntriesListView->SetSelectionMode(ESelectionMode::SingleToggle);
		}

		// Apply the restored search field state to the search box (disabled when no fields are selected)
		if (SearchFieldsMenu.IsValid())
		{
			SetSearchBoxEnabled(SearchFieldsMenu->AreAnyFieldsEnabled());
		}

		if (HeaderRowWidget.IsValid())
		{
			VisibleColumnsSettingsMenu = MakeShared<UE::Audio::Insights::FVisibleColumnsSettingsMenu<FAudioModulationDestinationVisibleColumns>>(HeaderRowWidget.ToSharedRef(), GetDefault<UAudioModulationInsightsSettings>()->DestinationsVisibleColumns);

			VisibleColumnsSettingsMenu->OnVisibleColumnsSettingsUpdated.AddSPLambda(this, [this]()
			{
				// Persist the column visibility state
				UAudioModulationInsightsSettings* const Settings = GetMutableDefault<UAudioModulationInsightsSettings>();
				VisibleColumnsSettingsMenu->WriteToSettings(Settings->DestinationsVisibleColumns);
				Settings->SavePropertyToConfigFile(GET_MEMBER_NAME_CHECKED(UAudioModulationInsightsSettings, DestinationsVisibleColumns));
			});

			SyncVisibleColumnsFromSettings();
		}

		return SNew(SVerticalBox)
			// Title
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeTitleWidget()
			]

			// Destinations table
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				TableDashboardWidget
			];
	}

	TSharedRef<SWidget> FAudioModulationDestinationsDashboardViewFactory::GenerateWidgetForColumn(TSharedRef<UE::Audio::Insights::IDashboardDataViewEntry> InRowData, const FName& Column)
	{
		using namespace UE::Audio::Insights;

		if (Column != ModulationDestinationColumnNames::ModulationDestinationReferenceColumnName)
		{
			return FTraceObjectTableDashboardViewFactory::GenerateWidgetForColumn(InRowData, Column);
		}

		return SNew(SHorizontalBox)
			.ToolTipText_Lambda([this, InRowData]()
			{
				return GetReferenceColumnTooltipText(FAudioModulationDestinationDashboardEntry::CastEntry(InRowData.Get()));
			})

			// Direct reference icon
			+ SHorizontalBox::Slot()
			.Padding(2.0f, 2.0f)
			.AutoWidth()
			[
				SNew(SImage)
				.Image(&FSlateStyle::Get().GetBrushEnsured("AudioInsights.Icon.CheckBoxCheck"))
				.Visibility_Lambda([this, InRowData]()
				{
					return GetDestinationReferenceSummary(FAudioModulationDestinationDashboardEntry::CastEntry(InRowData.Get())).bDirect ? EVisibility::Visible : EVisibility::Collapsed;
				})
			]

			// Indirect reference via Parameter Patch icon
			+ SHorizontalBox::Slot()
			.Padding(2.0f, 2.0f)
			.AutoWidth()
			[
				SNew(SImage)
				.Image(&FSlateStyle::Get().GetBrushEnsured("AudioInsights.Icon.Modulation.ParameterPatch"))
				.Visibility_Lambda([this, InRowData]()
				{
					return GetDestinationReferenceSummary(FAudioModulationDestinationDashboardEntry::CastEntry(InRowData.Get())).bIndirectParameterPatch ? EVisibility::Visible : EVisibility::Collapsed;
				})
			]

			// Indirect reference via Control Bus icon
			+ SHorizontalBox::Slot()
			.Padding(2.0f, 2.0f)
			.AutoWidth()
			[
				SNew(SImage)
				.Image(&FSlateStyle::Get().GetBrushEnsured("AudioInsights.Icon.Modulation.ControlBus"))
				.Visibility_Lambda([this, InRowData]()
				{
					return GetDestinationReferenceSummary(FAudioModulationDestinationDashboardEntry::CastEntry(InRowData.Get())).bIndirectControlBus ? EVisibility::Visible : EVisibility::Collapsed;
				})
			];
	}

	TSharedRef<SWidget> FAudioModulationDestinationsDashboardViewFactory::MakeTitleWidget()
	{
		return SNew(SBox)
			.Padding(8.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				// Title prefix
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AudioModulationDestinations_TitlePrefix", "Destinations:"))
				]

				// Watched modulator type icon
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SImage)
					.Image_Lambda([this]() -> const FSlateBrush*
					{
						const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();
						const FName IconName = WatchedEntry.IsValid() ? GetModulatorTraceTypeIconName(WatchedEntry->ModulatorType) : NAME_None;
						if (IconName == NAME_None)
						{
							return nullptr;
						}

						return &UE::Audio::Insights::FSlateStyle::Get().GetBrushEnsured(IconName);
					})
					.ToolTipText_Lambda([this]()
					{
						const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();

						return WatchedEntry.IsValid() ? GetModulatorTraceTypeName(WatchedEntry->ModulatorType) : FText::GetEmpty();
					})
					.Visibility_Lambda([this]()
					{
						const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();
						const bool bHasIcon = WatchedEntry.IsValid() && GetModulatorTraceTypeIconName(WatchedEntry->ModulatorType) != NAME_None;

						return bHasIcon ? EVisibility::Visible : EVisibility::Collapsed;
					})
				]

				// Watched modulator name and value
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.ColorAndOpacity(ModulatorColors::SelectedModulator)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([this]()
					{
						const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();

						if (!WatchedEntry.IsValid())
						{
							return FText::GetEmpty();
						}

						// Note: ControlBusMixes do not output a single value
						if (WatchedEntry->ModulatorType == EModulatorTraceType::ControlBusMix)
						{
							return WatchedEntry->GetDisplayNameAsFText();
						}

						return FText::Format(LOCTEXT("AudioModulationDestinations_TitleNameAndValue", "{0} : {1}"),
							WatchedEntry->GetDisplayNameAsFText(),
							FText::AsNumber(WatchedEntry->Value, UE::Audio::Insights::FSlateStyle::Get().GetLinearVolumeFloatFormat())
						);
					})
				]
			];
	}

	FAudioModulationDestinationsDashboardViewFactory::FDestinationReferenceSummary FAudioModulationDestinationsDashboardViewFactory::GetDestinationReferenceSummary(const FAudioModulationDestinationDashboardEntry& InDestinationEntry) const
	{
		FDestinationReferenceSummary Summary;

		const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();
		if (!WatchedEntry.IsValid())
		{
			return Summary;
		}

		for (const FModulatorId ModulatorId : InDestinationEntry.ModulatorIds)
		{
			if (ModulatorId == WatchedEntry->ModulatorId)
			{
				Summary.bDirect = true;
				continue;
			}

			const FReachableModulatorInfo* const ReachableInfo = ReachableModulators.Find(ModulatorId);
			if (ReachableInfo == nullptr)
			{
				continue;
			}

			// Note: Only Control Buses and Parameter Patches are reachable indirectly under value-flow traversal
			if (ReachableInfo->ModulatorType == EModulatorTraceType::ParameterPatch)
			{
				Summary.bIndirectParameterPatch = true;
			}
			else if (ReachableInfo->ModulatorType == EModulatorTraceType::ControlBus)
			{
				Summary.bIndirectControlBus = true;
			}
		}

		return Summary;
	}

	FText FAudioModulationDestinationsDashboardViewFactory::GetReferenceColumnTooltipText(const FAudioModulationDestinationDashboardEntry& InDestinationEntry) const
	{
		const TSharedPtr<const FAudioModulationDashboardEntry> WatchedEntry = WatchedModulatorEntry.Pin();
		if (!WatchedEntry.IsValid())
		{
			return FText::GetEmpty();
		}

		TArray<FText> DirectLines;
		TArray<FText> ParameterPatchLines;
		TArray<FText> ControlBusLines;
		TSet<FModulatorId> ProcessedModulatorIds;

		for (const FModulatorId ModulatorId : InDestinationEntry.ModulatorIds)
		{
			if (ProcessedModulatorIds.Contains(ModulatorId))
			{
				continue;
			}

			ProcessedModulatorIds.Add(ModulatorId);

			if (ModulatorId == WatchedEntry->ModulatorId)
			{
				DirectLines.Emplace(FText::Format(LOCTEXT("AudioModulationDestinations_ReferenceTooltipDirect", "Direct: {0} ({1})"), WatchedEntry->GetDisplayNameAsFText(), GetModulatorTraceTypeName(WatchedEntry->ModulatorType)));
				continue;
			}

			const FReachableModulatorInfo* const ReachableInfo = ReachableModulators.Find(ModulatorId);
			if (ReachableInfo == nullptr)
			{
				continue;
			}

			const FText IndirectLine = FText::Format(LOCTEXT("AudioModulationDestinations_ReferenceTooltipIndirect", "Via: {0} ({1})"), FText::FromString(ReachableInfo->DisplayName), GetModulatorTraceTypeName(ReachableInfo->ModulatorType));

			if (ReachableInfo->ModulatorType == EModulatorTraceType::ParameterPatch)
			{
				ParameterPatchLines.Emplace(IndirectLine);
			}
			else if (ReachableInfo->ModulatorType == EModulatorTraceType::ControlBus)
			{
				ControlBusLines.Emplace(IndirectLine);
			}
		}

		TArray<FText> TooltipLines = MoveTemp(DirectLines);
		TooltipLines.Append(MoveTemp(ParameterPatchLines));
		TooltipLines.Append(MoveTemp(ControlBusLines));

		if (TooltipLines.IsEmpty())
		{
			return FText::GetEmpty();
		}

		return FText::Join(FText::FromString(TEXT("\n")), TooltipLines);
	}

	const TMap<FName, UE::Audio::Insights::FTraceTableDashboardViewFactory::FColumnData>& FAudioModulationDestinationsDashboardViewFactory::GetColumns() const
	{
		auto CreateColumnData = []()
		{
			using namespace UE::Audio::Insights;

			return TMap<FName, FTraceTableDashboardViewFactory::FColumnData>
			{
				{
					ModulationDestinationColumnNames::ModulationDestinationAssetColumnName,
					{
						.DisplayName = LOCTEXT("AudioModulationDestinations_AssetColumnName", "Asset"),
						.GetDisplayValue = [](const IDashboardDataViewEntry& InData)
						{
							return FAudioModulationDestinationDashboardEntry::CastEntry(InData).GetDisplayNameAsFText();
						},
						.FillWidth = 0.2f,
						.HeaderRowTooltip = LOCTEXT("AudioModulationDestinations_AssetColumnTooltip", "The name of the asset that contains the modulation destination.")
					}
				},
				{
					ModulationDestinationColumnNames::ModulationDestinationTypeColumnName,
					{
						.DisplayName = LOCTEXT("AudioModulationDestinations_TypeColumnName", "Type"),
						.GetDisplayValue = [](const IDashboardDataViewEntry& InData)
						{
							return GetModulationDestinationTypeName(FAudioModulationDestinationDashboardEntry::CastEntry(InData).ModulationDestinationType);
						},
						.GetIconName = [](const IDashboardDataViewEntry& InData)
						{
							return GetModulationDestinationTypeIconName(FAudioModulationDestinationDashboardEntry::CastEntry(InData).ModulationDestinationType);
						},
						.FillWidth = 0.15f,
						.HeaderRowTooltip = LOCTEXT("AudioModulationDestinations_TypeColumnTooltip", "The type of destination the modulated value is applied to.")
					}
				},
				{
					ModulationDestinationColumnNames::ModulationDestinationColumnName,
					{
						.DisplayName = LOCTEXT("AudioModulationDestinations_DestinationColumnName", "Destination"),
						.GetDisplayValue = [](const IDashboardDataViewEntry& InData)
						{
							return FText::FromString(FAudioModulationDestinationDashboardEntry::CastEntry(InData).DestinationName);
						},
						.FillWidth = 0.15f,
						.HeaderRowTooltip = LOCTEXT("AudioModulationDestinations_DestinationColumnTooltip", "The name of the modulated property on the destination.")
					}
				},
				{
					ModulationDestinationColumnNames::ModulationDestinationValueColumnName,
					{
						.DisplayName = LOCTEXT("AudioModulationDestinations_ValueColumnName", "Value"),
						.GetDisplayValue = [](const IDashboardDataViewEntry& InData)
						{
							const FAudioModulationDestinationDashboardEntry& CastedInData = FAudioModulationDestinationDashboardEntry::CastEntry(InData);
							const bool bDisplayVolumeInDb = GetDefault<UAudioModulationInsightsSettings>()->VolumeDisplayMode == EAudioAmplitudeDisplayMode::Decibels;

							// Note: Volume values are traced in linear space when normalized and in decibels otherwise
							const bool bHasDecibelUnits = CastedInData.Units.ToString().Equals(TEXT("dB"), ESearchCase::IgnoreCase);
							if (bHasDecibelUnits && !bDisplayVolumeInDb)
							{
								const float LinearValue = CastedInData.bIsValueNormalized ? CastedInData.Value : Audio::ConvertToLinear(CastedInData.Value);

								return FText::AsNumber(LinearValue, FSlateStyle::Get().GetDefaultFloatFormat());
							}
							else if (bHasDecibelUnits)
							{
								const FText DecibelsText = CastedInData.bIsValueNormalized
									? AudioInsightsUtils::ConvertToDecibelsText(CastedInData.Value)
									: FText::AsNumber(CastedInData.Value, FSlateStyle::Get().GetAmpFloatFormat());

								return FText::Format(LOCTEXT("AudioModulationDestinations_ValueWithUnits", "{0} {1}"), DecibelsText, CastedInData.Units);
							}

							const FText ValueText = FText::AsNumber(CastedInData.Value, FSlateStyle::Get().GetDefaultFloatFormat());

							if (CastedInData.Units.IsEmpty())
							{
								return ValueText;
							}

							return FText::Format(LOCTEXT("AudioModulationDestinations_ValueWithUnits", "{0} {1}"), ValueText, CastedInData.Units);
						},
						.FillWidth = 0.15f,
						.HeaderRowTooltip = LOCTEXT("AudioModulationDestinations_ValueColumnTooltip", "The current modulated value of the destination.\nShown in the parameter's units where applicable.\nVolume values follow the Volume Display Mode setting.")
					}
				},
				{
					ModulationDestinationColumnNames::ModulationDestinationReferenceColumnName,
					{
						.DisplayName = LOCTEXT("AudioModulationDestinations_ReferenceColumnName", "Referenced"),
						.FixedWidth = 70.0f,
						.Alignment = HAlign_Center,
						.HeaderRowTooltip = LOCTEXT("AudioModulationDestinations_ReferenceColumnTooltip", "How the watched modulator reaches this destination.\nCheckmark: referenced directly.\nParameter Patch / Control Bus icons: referenced indirectly via modulators of that type.")
					}
				}
			};
		};

		static const TMap<FName, FTraceTableDashboardViewFactory::FColumnData> ColumnData = CreateColumnData();
		return ColumnData;
	}

	void FAudioModulationDestinationsDashboardViewFactory::SortTable()
	{
		if (SortByColumn == ModulationDestinationColumnNames::ModulationDestinationAssetColumnName)
		{
			SortByPredicate<FAudioModulationDestinationDashboardEntry>([](const FAudioModulationDestinationDashboardEntry& InEntryA, const FAudioModulationDestinationDashboardEntry& InEntryB)
			{
				return InEntryA.DisplayName.ToLower() < InEntryB.DisplayName.ToLower();
			});
		}
		else if (SortByColumn == ModulationDestinationColumnNames::ModulationDestinationTypeColumnName)
		{
			SortByPredicate<FAudioModulationDestinationDashboardEntry>([](const FAudioModulationDestinationDashboardEntry& InEntryA, const FAudioModulationDestinationDashboardEntry& InEntryB)
			{
				return InEntryA.ModulationDestinationType < InEntryB.ModulationDestinationType;
			});
		}
		else if (SortByColumn == ModulationDestinationColumnNames::ModulationDestinationColumnName)
		{
			SortByPredicate<FAudioModulationDestinationDashboardEntry>([](const FAudioModulationDestinationDashboardEntry& InEntryA, const FAudioModulationDestinationDashboardEntry& InEntryB)
			{
				return InEntryA.DestinationName.ToLower() < InEntryB.DestinationName.ToLower();
			});
		}
		else if (SortByColumn == ModulationDestinationColumnNames::ModulationDestinationValueColumnName)
		{
			SortByPredicate<FAudioModulationDestinationDashboardEntry>([](const FAudioModulationDestinationDashboardEntry& InEntryA, const FAudioModulationDestinationDashboardEntry& InEntryB)
			{
				return InEntryA.Value < InEntryB.Value;
			});
		}
		else if (SortByColumn == ModulationDestinationColumnNames::ModulationDestinationReferenceColumnName)
		{
			SortByPredicate<FAudioModulationDestinationDashboardEntry>([this](const FAudioModulationDestinationDashboardEntry& InEntryA, const FAudioModulationDestinationDashboardEntry& InEntryB)
			{
				// Lower rank = stronger reference: direct outranks patch, which outranks bus
				auto GetReferenceRank = [this](const FAudioModulationDestinationDashboardEntry& InEntry)
				{
					const FDestinationReferenceSummary Summary = GetDestinationReferenceSummary(InEntry);

					int32 Rank = 0;
					if (!Summary.bDirect)
					{
						Rank += 4;
					}
					if (!Summary.bIndirectParameterPatch)
					{
						Rank += 2;
					}
					if (!Summary.bIndirectControlBus)
					{
						Rank += 1;
					}

					return Rank;
				};

				return GetReferenceRank(InEntryA) < GetReferenceRank(InEntryB);
			});
		}
	}

	ETextJustify::Type FAudioModulationDestinationsDashboardViewFactory::GetColumnJustification(const FName& InColumnId) const
	{
		return InColumnId == ModulationDestinationColumnNames::ModulationDestinationAssetColumnName ? GetDefault<UAudioModulationInsightsSettings>()->NameJustification.GetValue() : ETextJustify::Left;
	}

	TOptional<ETextOverflowPolicy> FAudioModulationDestinationsDashboardViewFactory::GetColumnOverflowPolicy(const FName& InColumnId) const
	{
		return ModulationDestinationsPrivate::IsEllipsisColumn(InColumnId) ? ETextOverflowPolicy::Ellipsis : TOptional<ETextOverflowPolicy>();
	}

	TSharedPtr<SWidget> FAudioModulationDestinationsDashboardViewFactory::GetSearchFieldsMenuWidget()
	{
		if (!SearchFieldsMenu.IsValid())
		{
			UE::Audio::Insights::FSearchFieldsMenu<FAudioModulationDestinationSearchFields>::FFieldList Fields;
			Fields.Emplace(LOCTEXT("AudioModulationDestinationsSearch_Asset", "Asset"), &FAudioModulationDestinationSearchFields::bAsset);
			Fields.Emplace(LOCTEXT("AudioModulationDestinationsSearch_Destination", "Destination"), &FAudioModulationDestinationSearchFields::bDestination);

			SearchFieldsMenu = MakeShared<UE::Audio::Insights::FSearchFieldsMenu<FAudioModulationDestinationSearchFields>>(MoveTemp(Fields), GetDefault<UAudioModulationInsightsSettings>()->DestinationsSearchFields);

			SearchFieldsMenu->OnSearchFieldsUpdated.AddSPLambda(this, [this]()
			{
				// Persist the field-toggle state
				UAudioModulationInsightsSettings* const Settings = GetMutableDefault<UAudioModulationInsightsSettings>();
				SearchFieldsMenu->WriteToSettings(Settings->DestinationsSearchFields);
				Settings->SavePropertyToConfigFile(GET_MEMBER_NAME_CHECKED(UAudioModulationInsightsSettings, DestinationsSearchFields));

				// Re-run filtering with the current search text against the updated field set
				UpdateFilterReason = EProcessReason::FilterUpdated;

				// Disable (and clear) the search box when no fields are selected
				SetSearchBoxEnabled(SearchFieldsMenu->AreAnyFieldsEnabled());
			});
		}

		return SearchFieldsMenu->MakeComboButton();
	}

	void FAudioModulationDestinationsDashboardViewFactory::SyncSearchFieldsFromSettings()
	{
		if (!SearchFieldsMenu.IsValid())
		{
			return;
		}

		SearchFieldsMenu->ReadFromSettings(GetDefault<UAudioModulationInsightsSettings>()->DestinationsSearchFields);

		// Re-run filtering with the current search text against the updated field set
		UpdateFilterReason = EProcessReason::FilterUpdated;

		// Disable (and clear) the search box when no fields are selected
		SetSearchBoxEnabled(SearchFieldsMenu->AreAnyFieldsEnabled());
	}

	void FAudioModulationDestinationsDashboardViewFactory::OnHiddenColumnsListChanged()
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->OnHiddenColumnsListChanged();
		}
	}

	void FAudioModulationDestinationsDashboardViewFactory::BuildVisibleColumnsMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->BuildVisibleColumnsMenuContent(OutMenuBuilder);
		}
	}

	void FAudioModulationDestinationsDashboardViewFactory::SyncVisibleColumnsFromSettings()
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->ReadFromSettings(GetDefault<UAudioModulationInsightsSettings>()->DestinationsVisibleColumns);
		}
	}

	void FAudioModulationDestinationsDashboardViewFactory::ResetEntries()
	{
		DataViewEntries.Reset();
		WatchedModulatorEntry.Reset();
		ReachableModulators.Reset();
		RefreshFilteredEntriesListView();
	}

	void FAudioModulationDestinationsDashboardViewFactory::SetWatchedModulatorEntry(const TWeakPtr<const FAudioModulationDashboardEntry>& InWatchedModulatorEntry, TMap<FModulatorId, FReachableModulatorInfo>&& InReachableModulators)
	{
		// Note: The reachable set can change while the watched entry stays the same, as the traced contributor graph evolves
		const bool bWatchedEntryChanged = WatchedModulatorEntry.Pin() != InWatchedModulatorEntry.Pin();
		const bool bReachableModulatorsChanged = !ReachableModulators.OrderIndependentCompareEqual(InReachableModulators);

		if (!bWatchedEntryChanged && !bReachableModulatorsChanged)
		{
			return;
		}

		WatchedModulatorEntry = InWatchedModulatorEntry;
		ReachableModulators = MoveTemp(InReachableModulators);

		// Note: Refresh immediately so a selection change is reflected even while trace processing is paused (e.g. while scrubbing)
		ProcessEntries(EProcessReason::EntriesUpdated);
		RefreshFilteredEntriesListView();
	}

#if WITH_EDITOR
	FReply FAudioModulationDestinationsDashboardViewFactory::OnDataRowKeyInput(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) const
	{
		if (AssetContextMenuHelper.ProcessCommandBindings(InKeyEvent))
		{
			return FReply::Handled();
		}

		return UE::Audio::Insights::FTraceObjectTableDashboardViewFactory::OnDataRowKeyInput(InGeometry, InKeyEvent);
	}

	TSharedPtr<SWidget> FAudioModulationDestinationsDashboardViewFactory::OnConstructContextMenu()
	{
		return AssetContextMenuHelper.ContructContextMenuOptions();
	}

	void FAudioModulationDestinationsDashboardViewFactory::OnSelectionChanged(TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo)
	{
		UE::Audio::Insights::FTraceObjectTableDashboardViewFactory::OnSelectionChanged(SelectedItem, SelectInfo);

		if (SelectedItem.IsValid())
		{
			const TSharedPtr<UE::Audio::Insights::IObjectDashboardEntry> ObjectEntry = StaticCastSharedPtr<UE::Audio::Insights::IObjectDashboardEntry>(SelectedItem);
			AssetContextMenuHelper.SetAssetEntry(ObjectEntry);
		}
		else
		{
			AssetContextMenuHelper.ResetAssetEntry();
		}
	}
#endif // WITH_EDITOR

} // namespace AudioModulationInsights

#undef LOCTEXT_NAMESPACE
