// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/AudioEventLogDashboardViewFactory.h"

#include "Algo/AnyOf.h"
#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "AudioMixerTrace.h"
#include "Messages/AudioEventLogTraceMessages.h"
#include "Providers/AudioEventLogTraceProvider.h"

#define LOCTEXT_NAMESPACE "AudioInsightsEventLog"

namespace UE::Audio::Insights
{
	/////////////////////////////////////////////////////////////////////////////////////////
	// AudioEventLogPrivate
	namespace AudioEventLogPrivate
	{
		const FAudioEventLogDashboardEntry& CastEntry(const IDashboardDataViewEntry& InData)
		{
			return static_cast<const FAudioEventLogDashboardEntry&>(InData);
		};

		const FString CategorySoundActivity = LOCTEXT("EventLogCategory_SoundActivity", "Sound Activity").ToString();
		const FString CategoryVirtualization = LOCTEXT("EventLogCategory_Virtualization", "Virtualization").ToString();
		const FString CategoryPlayRequests = LOCTEXT("EventLogCategory_PlayRequests", "Play Requests").ToString();
		const FString CategoryStopRequests = LOCTEXT("EventLogCategory_StopRequests", "Stop Requests").ToString();
		const FString CategoryMessages = LOCTEXT("EventLogCategory_Messages", "Messages").ToString();
		const FString CategoryCustom = LOCTEXT("EventLogCategory_Custom", "Custom").ToString();

		const TMap<FString, TArray<FString>> GetInitEventTypeFilters()
		{
			using namespace ::Audio::Trace::EventLog;
			return 
			{
				{ 
					CategorySoundActivity,
					{
						ID::SoundStart,
						ID::SoundStop,
						ID::PauseSoundRequested,
						ID::ResumeSoundRequested
					}
				},
				
				{
					CategoryVirtualization,
					{
						ID::SoundVirtualized,
						ID::SoundRealized
					}
				},
				
				{
					CategoryPlayRequests,
					{
						ID::PlayRequestSoundHandle,
						ID::PlayRequestAudioComponent,
						ID::PlayRequestOneShot,
						ID::PlayRequestSoundAtLocation,
						ID::PlayRequestSound2D,
						ID::PlayRequestSlateSound
					}
				},

				{
					CategoryStopRequests,
					{
						ID::StopAllRequested,
						ID::StopRequestedSoundHandle,
						ID::StopRequestAudioComponent,
						ID::StopRequestActiveSound,
						ID::StopRequestSoundsUsingResource,
						ID::StopRequestConcurrency
					}
				},

				{
					CategoryMessages,
					{
						ID::FlushAudioDeviceRequested
					}
				},

				{
					CategoryCustom,
					{
						// Auto-populates with custom events from users which haven't been categorized 
					}
				}
			};
		}

		const FName MessageIDColumnID = "MessageID";
		const FName TimestampColumnID = "Timestamp";
		const FName PlayOrderColumnID = "PlayOrder";
		const FName EventColumnID = "Event";
		const FName AssetNameColumnID = "Asset";
		const FName ActorColumnID = "Actor";
		const FName CategoryColumnID = "Category";
	} // namespace AudioEventLogPrivate

	/////////////////////////////////////////////////////////////////////////////////////////
	// FAudioEventLogDashboardViewFactory
	FAudioEventLogDashboardViewFactory::FAudioEventLogDashboardViewFactory()
	{
		using namespace AudioEventLogPrivate;

		FTraceModule& AudioInsightsTraceModule = static_cast<FTraceModule&>(FAudioInsightsModule::GetChecked().GetTraceModule());

		const TSharedPtr<FAudioEventLogTraceProvider> AudioEventLogTraceProvider = MakeShared<FAudioEventLogTraceProvider>();

		AudioInsightsTraceModule.AddTraceProvider(AudioEventLogTraceProvider);

		Providers = TArray<TSharedPtr<FTraceProviderBase>>
		{
			AudioEventLogTraceProvider
		};

		SortByColumn = TimestampColumnID;
		SortMode = EColumnSortMode::Ascending;

		CommandList = MakeShared<FUICommandList>();

#if WITH_EDITOR
		FAudioEventLogSettings::OnReadSettings.AddRaw(this, &FAudioEventLogDashboardViewFactory::OnReadEditorSettings);
		FAudioEventLogSettings::OnWriteSettings.AddRaw(this, &FAudioEventLogDashboardViewFactory::OnWriteEditorSettings);
#endif // WITH_EDITOR
	}

	FAudioEventLogDashboardViewFactory::~FAudioEventLogDashboardViewFactory()
	{
#if WITH_EDITOR
		FAudioEventLogSettings::OnReadSettings.RemoveAll(this);
		FAudioEventLogSettings::OnWriteSettings.RemoveAll(this);
#endif // WITH_EDITOR
	}

	FName FAudioEventLogDashboardViewFactory::GetName() const
	{
		return "EventLog";
	}

	FText FAudioEventLogDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_AudioEventLog_Name", "Event Log");
	}

	EDefaultDashboardTabStack FAudioEventLogDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::Log;
	}

	FSlateIcon FAudioEventLogDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon.Log");
	}

	TSharedRef<SWidget> FAudioEventLogDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
#if WITH_EDITOR
		FAudioEventLogSettings::OnRequestReadSettings.Broadcast();
#else
		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
		AudioInsightsModule.GetTimingViewExtender().OnTimingViewTimeMarkerChanged.AddSP(this, &FAudioEventLogDashboardViewFactory::OnTimingViewTimeMarkerChanged);
#endif // WITH_EDITOR

		if (!DashboardWidget.IsValid())
		{
			DashboardWidget = FTraceTableDashboardViewFactory::MakeWidget(OwnerTab, SpawnTabArgs);

			if (FilteredEntriesListView.IsValid())
			{
				FilteredEntriesListView->SetSelectionMode(ESelectionMode::SingleToggle);
			}
		}

		return DashboardWidget->AsShared();
	}

	void FAudioEventLogDashboardViewFactory::RefreshFilteredEntriesListView()
	{
		FTraceObjectTableDashboardViewFactory::RefreshFilteredEntriesListView();

		if (FilteredEntriesListView.IsValid())
		{
			if (FilteredEntriesListView->GetNumItemsSelected() == 0)
			{
				if (SortMode == EColumnSortMode::Ascending)
				{
					FilteredEntriesListView->ScrollToBottom();
				}
				else if (SortMode == EColumnSortMode::Descending)
				{
					FilteredEntriesListView->ScrollToTop();
				}
			}
		}
	}

	void FAudioEventLogDashboardViewFactory::ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason)
	{
		const FString FilterString = GetSearchFilterText().ToString();
		FTraceTableDashboardViewFactory::FilterEntries<FAudioEventLogTraceProvider>([this, &FilterString](const IDashboardDataViewEntry& Entry)
		{
			UpdateCustomEventLogFilters(Entry);

			const FAudioEventLogDashboardEntry& EventLogEntry = static_cast<const FAudioEventLogDashboardEntry&>(Entry);

			const FEventLogFilterID* FilterID = EventFilterTypes.Find(EventLogEntry.EventName);

			const bool bPassesEventTypeFilter = FilterID ? PassesEventTypeFilter(*FilterID) : true;

			if (bPassesEventTypeFilter)
			{
				if (EventLogEntry.GetDisplayName().ToString().Contains(FilterString) || EventLogEntry.ActorName.Contains(FilterString))
				{
					return true;
				}
			}

			return false;
		});
	}

	const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& FAudioEventLogDashboardViewFactory::GetColumns() const
	{
		using namespace AudioEventLogPrivate;

		auto CreateColumnData = [this]()
		{
			FAudioEventLogVisibleColumns VisibleColumns;
			if (VisibleColumnSettings.IsSet())
			{
				// Use the values loaded from the settings:
				VisibleColumns = VisibleColumnSettings.GetValue();
			}

			return TMap<FName, FTraceTableDashboardViewFactory::FColumnData>
			{
				{
					MessageIDColumnID,
					{
						LOCTEXT("AudioEventLog_MessageIDColumnDisplayName", "ID"),
						[](const IDashboardDataViewEntry& InData) { return FText::AsNumber(AudioEventLogPrivate::CastEntry(InData).MessageID); },
						nullptr /* GetIconName */,
						!VisibleColumns.GetIsVisible(MessageIDColumnID) /* bDefaultHidden */,
						0.1f /* FillWidth */
					}
				},
				{
					TimestampColumnID,
					{
						LOCTEXT("AudioEventLog_TimestampColumnDisplayName", "Timestamp"),
						[](const IDashboardDataViewEntry& InData) { return FText::AsNumber(AudioEventLogPrivate::CastEntry(InData).Timestamp, FSlateStyle::Get().GetTimeFormat()); },
						nullptr /* GetIconName */,
						!VisibleColumns.GetIsVisible(TimestampColumnID) /* bDefaultHidden */,
						0.15f /* FillWidth */
					}
				},
				{
					PlayOrderColumnID,
					{
						LOCTEXT("AudioEventLog_PlayOrderColumnDisplayName", "Play Order"),
						[](const IDashboardDataViewEntry& InData)
						{ 
							const uint32 PlayOrder = AudioEventLogPrivate::CastEntry(InData).PlayOrder;
							if (PlayOrder == INDEX_NONE)
							{
								return FText::GetEmpty();
							}

							return FText::AsNumber(AudioEventLogPrivate::CastEntry(InData).PlayOrder);
						},
						nullptr /* GetIconName */,
						!VisibleColumns.GetIsVisible(PlayOrderColumnID) /* bDefaultHidden */,
						0.15f /* FillWidth */
					}
				},
				{
					EventColumnID,
					{
						LOCTEXT("AudioEventLog_EventColumnDisplayName", "Event"),
						[](const IDashboardDataViewEntry& InData) { return FText::FromString(AudioEventLogPrivate::CastEntry(InData).EventName); },
						nullptr /* GetIconName */,
						!VisibleColumns.GetIsVisible(EventColumnID) /* bDefaultHidden */,
						0.2f  /* FillWidth */
					}
				},
				{
					AssetNameColumnID,
					{
						LOCTEXT("AudioEventLog_AssetColumnDisplayName", "Asset"),
						[](const IDashboardDataViewEntry& InData) { return AudioEventLogPrivate::CastEntry(InData).GetDisplayName(); },
						[this](const IDashboardDataViewEntry& InData) -> FName
						{
							const FAudioEventLogDashboardEntry& Entry = CastEntry(InData);

							switch (Entry.Category)
							{
								case EAudioEventLogSoundCategory::MetaSound:
									return FName("AudioInsights.Icon.SoundDashboard.MetaSound");
								case EAudioEventLogSoundCategory::SoundCue:
									return FName("AudioInsights.Icon.SoundDashboard.SoundCue");
								case EAudioEventLogSoundCategory::ProceduralSource:
									return FName("AudioInsights.Icon.SoundDashboard.ProceduralSource");
								case EAudioEventLogSoundCategory::SoundWave:
									return FName("AudioInsights.Icon.SoundDashboard.SoundWave");
								case EAudioEventLogSoundCategory::SoundCueTemplate:
									return FName("AudioInsights.Icon.SoundDashboard.SoundCue");
								case EAudioEventLogSoundCategory::None:
								default:
									break;
							}

							return NAME_None;
						},
						!VisibleColumns.GetIsVisible(AssetNameColumnID) /* bDefaultHidden */,
						0.3f  /* FillWidth */
					}
				},
				{
					ActorColumnID,
					{
						LOCTEXT("AudioEventLog_ActorColumnDisplayName", "Actor"),
						[](const IDashboardDataViewEntry& InData) { return FText::FromString(AudioEventLogPrivate::CastEntry(InData).ActorName); },
						[this](const IDashboardDataViewEntry& InData) -> FName
						{
							return CastEntry(InData).ActorIconName;
						},
						!VisibleColumns.GetIsVisible(ActorColumnID) /* bDefaultHidden */,
						0.3f  /* FillWidth */
					}
				},
				{
					CategoryColumnID,
					{
						LOCTEXT("AudioEventLog_CategoryColumnDisplayName", "Category"),
						[](const IDashboardDataViewEntry& InData) { return FText::FromString(AudioEventLogPrivate::CastEntry(InData).CategoryName); },
						nullptr /* GetIconName */,
						!VisibleColumns.GetIsVisible(CategoryColumnID) /* bDefaultHidden */,
						0.3f  /* FillWidth */
					}
				}
			};
		};

		static const TMap<FName, FTraceTableDashboardViewFactory::FColumnData> ColumnData = CreateColumnData();
		return ColumnData;
	}

	void FAudioEventLogDashboardViewFactory::SortTable()
	{
		using namespace AudioEventLogPrivate;

		auto SortByMessageID = [](const FAudioEventLogDashboardEntry& First, const FAudioEventLogDashboardEntry& Second)
		{
			return First.MessageID < Second.MessageID;
		};

		auto SortByTimestamp = [&SortByMessageID](const FAudioEventLogDashboardEntry& First, const FAudioEventLogDashboardEntry& Second)
		{
			const double ComparisonDiff = First.Timestamp - Second.Timestamp;

			if (FMath::IsNearlyZero(ComparisonDiff, UE_KINDA_SMALL_NUMBER))
			{
				return SortByMessageID(First, Second);
			}

			return ComparisonDiff < 0.0;
		};

		SortByPredicate(SortByTimestamp);
	}

	bool FAudioEventLogDashboardViewFactory::IsColumnSortable(const FName& ColumnId) const
	{
		using namespace AudioEventLogPrivate;

		return ColumnId == TimestampColumnID;
	}

	void FAudioEventLogDashboardViewFactory::OnHiddenColumnsListChanged()
	{
		// Update and save settings to reload it on the next Editor sessions
		if (VisibleColumnSettings && HeaderRowWidget)
		{
			for (const SHeaderRow::FColumn& Column : HeaderRowWidget->GetColumns())
			{
				VisibleColumnSettings->SetIsVisible(Column.ColumnId, Column.bIsVisible);
			}

#if WITH_EDITOR
			FAudioEventLogSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR
		}
	}

	TSharedPtr<SWidget> FAudioEventLogDashboardViewFactory::CreateFilterBarButtonWidget()
	{
		if (!FilterBarButton.IsValid())
		{
			CreateFilterBarWidget();
			FilterBarButton = SBasicFilterBar<FEventLogFilterID>::MakeAddFilterButton(StaticCastSharedPtr<SAudioFilterBar<FEventLogFilterID>>(FilterBar).ToSharedRef()).ToSharedPtr();
		}

		return FilterBarButton;
	}

	TSharedRef<SWidget> FAudioEventLogDashboardViewFactory::CreateFilterBarWidget()
	{
		using namespace AudioEventLogPrivate;

		if (!FilterBar.IsValid())
		{
			const TMap<FString, TArray<FString>> InitEventTypeFilters = GetInitEventTypeFilters();

			TArray<TSharedRef<FFilterBase<FEventLogFilterID>>> Filters;

			for (const auto& [Category, EventTypes] : InitEventTypeFilters)
			{
				const TSharedPtr<FFilterCategory>& FilterCategory = FilterCategories.FindOrAdd(Category, MakeShared<FFilterCategory>(FText::FromString(Category), FText::GetEmpty()));
				for (const FString& EventType : EventTypes)
				{
					Filters.Add(CreateNewEventFilterType(FilterCategory, EventType));
				}
			}
			
			SAssignNew(FilterBar, SAudioFilterBar<FEventLogFilterID>)
			.CustomFilters(Filters)
			.UseSectionsForCategories(false)
			.OnFilterChanged_Lambda([this, Filters]()
			{
				UpdateFilterReason = EProcessReason::FilterUpdated;
			});
		}

		return FilterBar.ToSharedRef();
	}

	TSharedRef<SWidget> FAudioEventLogDashboardViewFactory::OnGetSettingsMenuContent()
	{
		FMenuBuilder MenuBuilder(false /*bShouldCloseWindowAfterMenuSelection*/, CommandList);

		MenuBuilder.BeginSection("AudioEventLogSettingActions", LOCTEXT("AudioEventLog_Settings_HeaderText", "Settings"));
		{
			// Visible columns
			MenuBuilder.AddSubMenu
			(
				LOCTEXT("AudioEventLog_Settings_VisibleColumns", "Visible Columns"),
				LOCTEXT("AudioEventLog_Settings_VisibleColumnsTooltip", "Show/hide columns"),
				FNewMenuDelegate::CreateRaw(this, &FAudioEventLogDashboardViewFactory::BuildVisibleColumnsMenuContent)
			);
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	FText FAudioEventLogDashboardViewFactory::OnGetSettingsMenuToolTip()
	{
		return LOCTEXT("AudioEventLog_Settings_TooltipText", "Event log settings");
	}

	void FAudioEventLogDashboardViewFactory::OnSelectionChanged(TSharedPtr<IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo)
	{
		using namespace AudioEventLogPrivate;

		if (!FilteredEntriesListView.IsValid())
		{
			return;
		}

		if (!SelectedItem.IsValid())
		{
			FilteredEntriesListView->ClearHighlightedItems();
			return;
		}

		const FAudioEventLogDashboardEntry& SelectedEventLogEntry = CastEntry(*SelectedItem);
		if (SelectedEventLogEntry.PlayOrder == INDEX_NONE)
		{
			FilteredEntriesListView->ClearHighlightedItems();
		}
		else
		{
			for (const TSharedPtr<IDashboardDataViewEntry>& Entry : DataViewEntries)
			{
				if (!Entry.IsValid())
				{
					continue;
				}

				FilteredEntriesListView->SetItemHighlighted(Entry, CastEntry(*Entry).PlayOrder == SelectedEventLogEntry.PlayOrder);
			}
		}

		if (SelectInfo != ESelectInfo::Type::Direct)
		{
#if WITH_EDITOR
			// TODO UE-301957: Set timemarker via delegate
#else
			FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
			AudioInsightsModule.GetTimingViewExtender().SetTimeMarker(SelectedEventLogEntry.Timestamp);
#endif // WITH_EDITOR
		}
	}

	const FTableRowStyle* FAudioEventLogDashboardViewFactory::GetRowStyle() const
	{
		return &FSlateStyle::Get().GetWidgetStyle<FTableRowStyle>("TreeDashboard.TableViewRow");
	}

	void FAudioEventLogDashboardViewFactory::UpdateCustomEventLogFilters(const IDashboardDataViewEntry& Entry)
	{
		using namespace AudioEventLogPrivate;

		const FAudioEventLogDashboardEntry& EventLogEntry = CastEntry(Entry);

		if (!EventFilterTypes.Contains(EventLogEntry.EventName))
		{
			CreateFilterBarWidget();

			const TSharedPtr<FFilterCategory>& CustomCategory = FilterCategories.FindOrAdd(CategoryCustom, MakeShared<FFilterCategory>(FText::FromString(CategoryCustom), FText::GetEmpty()));
			FilterBar->AddFilter(CreateNewEventFilterType(CustomCategory, EventLogEntry.EventName));
		}
	}

	TSharedRef<FAudioEventLogFilter> FAudioEventLogDashboardViewFactory::CreateNewEventFilterType(const TSharedPtr<FFilterCategory>& FilterCategory, const FString& EventType)
	{
		static FEventLogFilterID FilterID = 0;

		TSharedPtr<FAudioEventLogFilter> Filter = MakeShared<FAudioEventLogFilter>(FilterID,
																				   EventType,
																				   FText::FromString(EventType),
																				   NAME_None,
																				   FText::GetEmpty(),
																				   FLinearColor::MakeRandomColor(),
																				   FilterCategory);
		EventFilterTypes.Add(EventType, FilterID++);
		return Filter.ToSharedRef();
	}

	bool FAudioEventLogDashboardViewFactory::PassesEventTypeFilter(const FEventLogFilterID EventLogID) const
	{
		if (!FilterBar.IsValid())
		{
			return true;
		}

		TSharedPtr<TFilterCollection<FEventLogFilterID>> ActiveFilters = FilterBar->GetAllActiveFilters();
		
		if (!ActiveFilters.IsValid() || ActiveFilters->Num() == 0)
		{
			return true;
		}
		
		for (int32 FilterIndex = 0; FilterIndex < ActiveFilters->Num(); ++FilterIndex)
		{
			if (ActiveFilters->GetFilterAtIndex(FilterIndex)->PassesFilter(EventLogID))
			{
				return true;
			}
		}

		return false;
	}

	void FAudioEventLogDashboardViewFactory::BuildVisibleColumnsMenuContent(FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.AddMenuEntry
		(
			TAttribute<FText>::CreateSP(this, &FAudioEventLogDashboardViewFactory::GetToggleAllColumnsVisibilityText),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &FAudioEventLogDashboardViewFactory::ToggleAllColumnsVisibility),
				FCanExecuteAction::CreateLambda([]() { return true; }),
				FGetActionCheckState::CreateSP(this, &FAudioEventLogDashboardViewFactory::GetToggleAllColumnsVisibilityCheckState)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		for (const SHeaderRow::FColumn& Column : HeaderRowWidget->GetColumns())
		{
			MenuBuilder.AddMenuEntry
			(
				Column.DefaultText,
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction
				(
					FExecuteAction::CreateSP(this, &FAudioEventLogDashboardViewFactory::ToggleColumnVisibility, Column.ColumnId),
					FCanExecuteAction::CreateLambda([]() { return true; }),
					FGetActionCheckState::CreateSP(this, &FAudioEventLogDashboardViewFactory::GetIsColumnVisibleCheckedState, Column.ColumnId)
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
	}

	void FAudioEventLogDashboardViewFactory::ToggleColumnVisibility(FName ColumnId)
	{
		const bool bIsColumnVisible = HeaderRowWidget->IsColumnVisible(ColumnId);
		HeaderRowWidget->SetShowGeneratedColumn(ColumnId, !bIsColumnVisible);
	}

	ECheckBoxState FAudioEventLogDashboardViewFactory::GetIsColumnVisibleCheckedState(FName ColumnId) const
	{
		return HeaderRowWidget->IsColumnVisible(ColumnId) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void FAudioEventLogDashboardViewFactory::ToggleAllColumnsVisibility()
	{
		const ECheckBoxState CurrentState = GetToggleAllColumnsVisibilityCheckState();
		const bool bVisibleIsDesired = CurrentState == ECheckBoxState::Unchecked || CurrentState == ECheckBoxState::Undetermined;

		// Null our VisibleColumnSettings TOptional while updating HeaderRowWidget so that we ignore OnHiddenColumnsListChanged callbacks:
		VisibleColumnSettings.Reset();

		for (const SHeaderRow::FColumn& Column : HeaderRowWidget->GetColumns())
		{
			if (Column.bIsVisible != bVisibleIsDesired)
			{
				HeaderRowWidget->SetShowGeneratedColumn(Column.ColumnId, bVisibleIsDesired);
			}
		}

		// Reinitialize the VisibleColumnSettings and perform a single OnHiddenColumnsListChanged call to update it and persist the settings:
		VisibleColumnSettings.Emplace();
		OnHiddenColumnsListChanged();
	}

	ECheckBoxState FAudioEventLogDashboardViewFactory::GetToggleAllColumnsVisibilityCheckState() const
	{
		const TIndirectArray<SHeaderRow::FColumn>& Columns = HeaderRowWidget->GetColumns();
		const bool bAnyColumnsVisible = Algo::AnyOf(Columns, [](const SHeaderRow::FColumn& Column) { return Column.bIsVisible; });
		const bool bAnyColumnsInvisible = Algo::AnyOf(Columns, [](const SHeaderRow::FColumn& Column) { return !Column.bIsVisible; });

		if (bAnyColumnsVisible && bAnyColumnsInvisible)
		{
			return ECheckBoxState::Undetermined;
		}
		else if (bAnyColumnsVisible)
		{
			return ECheckBoxState::Checked;
		}
		else
		{
			return ECheckBoxState::Unchecked;
		}
	}

	FText FAudioEventLogDashboardViewFactory::GetToggleAllColumnsVisibilityText() const
	{
		switch (GetToggleAllColumnsVisibilityCheckState())
		{
			case ECheckBoxState::Unchecked:
			case ECheckBoxState::Undetermined:
				return LOCTEXT("AudioEventLog_VisibleColumns_SelectAll", "Select: All");
			case ECheckBoxState::Checked:
				return LOCTEXT("AudioEventLog_VisibleColumns_SelectNone", "Select: None");
			default:
				return FText::GetEmpty();
		}
	}

	void FAudioEventLogDashboardViewFactory::SortByPredicate(TFunctionRef<bool(const FAudioEventLogDashboardEntry&, const FAudioEventLogDashboardEntry&)> Predicate)
	{
		using namespace AudioEventLogPrivate;

		auto SortDashboardEntries = [this](const TSharedPtr<IDashboardDataViewEntry>& First, const TSharedPtr<IDashboardDataViewEntry>& Second, TFunctionRef<bool(const FAudioEventLogDashboardEntry&, const FAudioEventLogDashboardEntry&)> Predicate)
		{
			return Predicate(CastEntry(*First), CastEntry(*Second));
		};

		if (SortMode == EColumnSortMode::Ascending)
		{
			DataViewEntries.Sort([&SortDashboardEntries, &Predicate](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
			{
				return SortDashboardEntries(A, B, Predicate);
			});
		}
		else if (SortMode == EColumnSortMode::Descending)
		{
			DataViewEntries.Sort([&SortDashboardEntries, &Predicate](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
			{
				return SortDashboardEntries(B, A, Predicate);
			});
		}
	}

#if WITH_EDITOR
	void FAudioEventLogDashboardViewFactory::OnReadEditorSettings(const FAudioEventLogSettings& InSettings)
	{
		// If HeaderRowWidget is already created, update it with the desired visible columns:
		if (HeaderRowWidget)
		{
			// Null our VisibleColumnSettings TOptional while updating HeaderRowWidget so that we ignore OnHiddenColumnsListChanged callbacks:
			VisibleColumnSettings.Reset();

			for (const SHeaderRow::FColumn& Column : HeaderRowWidget->GetColumns())
			{
				const bool bShowColumn = InSettings.VisibleColumns.GetIsVisible(Column.ColumnId);
				if (Column.bIsVisible != bShowColumn)
				{
					HeaderRowWidget->SetShowGeneratedColumn(Column.ColumnId, bShowColumn);
				}
			}
		}

		VisibleColumnSettings = InSettings.VisibleColumns;
	}

	void FAudioEventLogDashboardViewFactory::OnWriteEditorSettings(FAudioEventLogSettings& OutSettings)
	{
		if (VisibleColumnSettings)
		{
			OutSettings.VisibleColumns = VisibleColumnSettings.GetValue();
		}
	}
#endif // WITH_EDITOR

#if !WITH_EDITOR
	void FAudioEventLogDashboardViewFactory::OnTimingViewTimeMarkerChanged(double InTimeMarker)
	{
		using namespace AudioEventLogPrivate;

		if (!FilteredEntriesListView.IsValid())
		{
			return;
		}

		// We assume the data entries are in timestamp order (earliest to latest)
		for (int32 Index = 0; Index < DataViewEntries.Num(); ++Index)
		{
			const TSharedPtr<IDashboardDataViewEntry>& Entry = DataViewEntries[Index];
			if (!Entry.IsValid())
			{
				continue;
			}

			const FAudioEventLogDashboardEntry& EventLogEntry = CastEntry(*Entry);
			if (EventLogEntry.Timestamp == InTimeMarker)
			{
				FilteredEntriesListView->SetSelection(Entry);
				break;
			}
			else if (EventLogEntry.Timestamp > InTimeMarker)
			{
				const int32 SelectedIndex = Index - 1;
				if (SelectedIndex < 0)
				{
					FilteredEntriesListView->ClearSelection();
				}
				else
				{
					FilteredEntriesListView->SetSelection(DataViewEntries[SelectedIndex]);
				}

				break;
			}
			// If we've reached the last entry, the timemarker must be beyond the final entry
			// Select the last entry in the list in this case
			else if (Index == DataViewEntries.Num() - 1)
			{
				FilteredEntriesListView->SetSelection(Entry);
			}
		}
	}
#endif // !WITH_EDITOR

} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
