// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Views/AudioBusDashboardViewFactory.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "AudioInsightsTimingViewExtender.h"
#include "IAudioInsightsModule.h"
#include "Internationalization/Text.h"
#include "Providers/AudioMeterProvider.h"
#include "Providers/AudioBusTraceProvider.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace FAudioBusDashboardViewFactoryPrivate
	{
		const FAudioBusDashboardEntry& CastEntry(const IDashboardDataViewEntry& InData)
		{
			return static_cast<const FAudioBusDashboardEntry&>(InData);
		};

		const FSlateColor AudioBusMeterTextColor(FColor(80, 200, 255));

		const FName MeterColumnName        = "Meter";
		const FText MeterColumnDisplayName = LOCTEXT("AudioBusDashboard_MeterColumnDisplayName", "Meter");
		const FText MeterColumnTooltip     = LOCTEXT("AudioBusDashboard_MeterColumnTooltip", "Enable/disable the meter for an audio bus.");
		const FText MeterButtonTooltip     = LOCTEXT("AudioBusDashboard_MeterButtonTooltip", "Enable/disable the meter for this audio bus.");

		const TSharedPtr<FAudioBusDashboardEntry>* FindAudioBusEntry(const TSharedPtr<FAudioBusTraceProvider>& InAudioBusProvider, const ::Audio::FDeviceId InDeviceId, const uint32 InEntryId)
		{
			if (!InAudioBusProvider.IsValid())
			{
				return nullptr;
			}

			const FAudioBusTraceProvider::FDeviceData* const DeviceData = InAudioBusProvider->GetDeviceDataMap().Find(InDeviceId);

			return DeviceData != nullptr ? DeviceData->Find(InEntryId) : nullptr;
		}
	}

	FAudioBusDashboardViewFactory::FAudioBusDashboardViewFactory()
	{
		IAudioInsightsTraceModule& AudioInsightsTraceModule = IAudioInsightsModule::GetChecked().GetTraceModule();

		AudioBusProvider = MakeShared<FAudioBusTraceProvider>();

		AudioInsightsTraceModule.AddTraceProvider(AudioBusProvider);

		Providers = TArray<TSharedPtr<FTraceProviderBase>>
		{
			AudioBusProvider
		};

		SortByColumn = "Name";
		SortMode     = EColumnSortMode::Ascending;

		AudioBusProvider->OnAudioBusAdded.BindRaw(this, &FAudioBusDashboardViewFactory::HandleOnAudioBusAdded);
		AudioBusProvider->OnAudioBusRemoved.BindRaw(this, &FAudioBusDashboardViewFactory::HandleOnAudioBusRemoved);
		AudioBusProvider->OnAudioBusListUpdated.BindRaw(this, &FAudioBusDashboardViewFactory::RequestListRefresh);
		AudioBusProvider->OnTimeMarkerUpdated.BindRaw(this, &FAudioBusDashboardViewFactory::HandleOnTimeMarkerUpdated);

		FAudioMeterProvider::OnGetAudioBusMeterToggleState.BindRaw(this, &FAudioBusDashboardViewFactory::HandleGetMeterToggleState);
		FAudioMeterProvider::OnSetAudioBusMeterEnabled.BindRaw(this, &FAudioBusDashboardViewFactory::HandleSetMeterEnabled);
	}

	FAudioBusDashboardViewFactory::~FAudioBusDashboardViewFactory()
	{
		AudioBusProvider->OnAudioBusAdded.Unbind();
		AudioBusProvider->OnAudioBusRemoved.Unbind();
		AudioBusProvider->OnAudioBusListUpdated.Unbind();
		AudioBusProvider->OnTimeMarkerUpdated.Unbind();

		FAudioMeterProvider::OnGetAudioBusMeterToggleState.Unbind();
		FAudioMeterProvider::OnSetAudioBusMeterEnabled.Unbind();
	}

	FName FAudioBusDashboardViewFactory::GetName() const
	{
		return "AudioBus";
	}

	FText FAudioBusDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_AudioBus_DisplayName", "AudioBuses");
	}
	
	FSlateIcon FAudioBusDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon");
	}

	EDefaultDashboardTabStack FAudioBusDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::Analysis;
	}

	TSharedRef<SWidget> FAudioBusDashboardViewFactory::GenerateWidgetForColumn(TSharedRef<IDashboardDataViewEntry> InRowData, const FName& InColumnName)
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		if (InColumnName == "Active")
		{
			static const FLinearColor DarkGreen(0.027f, 0.541f, 0.22f);
			static const float Radius = 4.0f;
			static const FVector2f Size(7.0f, 7.0f);
			static const FSlateRoundedBoxBrush GreenRoundedBrush(DarkGreen, Radius, Size);

			return SNew(SBox)
				.Clipping(EWidgetClipping::ClipToBounds)
				.Padding(6.0f)
				.Visibility_Lambda([InRowData]()
				{ 
					const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(InRowData.Get());
					return AudioBusDashboardEntry.bHasActivity ? EVisibility::Visible : EVisibility::Hidden;
				})
				[
					SNew(SImage)
					.Image(&GreenRoundedBrush)
				];
		}
		else if (InColumnName == MeterColumnName)
		{
			const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*InRowData);

			if (CheckedAudioBuses.Contains(AudioBusDashboardEntry.AudioBusId) && !AudioBusDashboardEntry.AudioMeterInfo->EnvelopeValues.IsEmpty())
			{
				FAudioMeterProvider::OnUpdateAudioMeterInfo.ExecuteIfBound(AudioBusDashboardEntry.AudioBusId, AudioBusDashboardEntry.AudioMeterInfo, AudioBusDashboardEntry.GetDisplayName());
			}

			// Meter enable/disable toggle
			return SNew(SCheckBox)
				.HAlign(EHorizontalAlignment::HAlign_Center)
				.Style(&FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("SoundDashboard.MuteSoloButton"))
				.IsChecked_Lambda([this, InRowData]()
				{
					const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*InRowData);

					return CheckedAudioBuses.Contains(AudioBusDashboardEntry.AudioBusId) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, InRowData](ECheckBoxState NewState)
				{
					const bool bIsChecked = NewState == ECheckBoxState::Checked;

					// When the clicked row is part of the current multi-selection, the new state propagates to
					// every selected row (bulk-enable after Shift+Click). Otherwise it only affects the clicked row.
					TArray<TSharedPtr<IDashboardDataViewEntry>> EntriesToToggle;

					if (FilteredEntriesListView.IsValid())
					{
						const TArray<TSharedPtr<IDashboardDataViewEntry>> SelectedItems = FilteredEntriesListView->GetSelectedItems();

						if (SelectedItems.Contains(InRowData.ToSharedPtr()))
						{
							EntriesToToggle = SelectedItems;
						}
					}

					// Clicked row is not part of the current selection: toggle only that one row.
					if (EntriesToToggle.IsEmpty())
					{
						EntriesToToggle.Emplace(InRowData.ToSharedPtr());
					}

					for (const TSharedPtr<IDashboardDataViewEntry>& Entry : EntriesToToggle)
					{
						if (Entry.IsValid())
						{
							const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*Entry);
							SetAudioBusEnvelopeFollowerEnabled(AudioBusDashboardEntry, bIsChecked);
						}
					}
				})
				[
					// Meters icon, tinted with the row color when enabled and transparent when disabled
					SNew(SImage)
					.Image_Lambda([this, InRowData]()
					{
						const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*InRowData);
						const bool bIsEnabled = CheckedAudioBuses.Contains(AudioBusDashboardEntry.AudioBusId);
						const FName IconName = bIsEnabled ? "AudioInsights.Icon.MetersVertical" : "AudioInsights.Icon.SoundDashboard.Transparent";

						return FSlateStyle::Get().GetBrush(IconName);
					})
					.ToolTipText(MeterButtonTooltip)
					.ColorAndOpacity_Lambda([InRowData]()
					{
						return CastEntry(*InRowData).GetEntryColor();
					})
				];
		}
		else if (InColumnName == "Name")
		{
			const FColumnData& ColumnData = GetColumns()[InColumnName];
			const FText ValueText = ColumnData.GetDisplayValue(InRowData.Get());

			if (ValueText.IsEmpty())
			{
				return SNullWidget::NullWidget;
			}

			const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*InRowData);

			return SNew(SHorizontalBox)
				.Clipping(EWidgetClipping::ClipToBounds)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(ValueText)
					.ToolTipText(ValueText)
					.ColorAndOpacity(AudioBusDashboardEntry.AudioBusType == EAudioBusType::CodeGenerated ? AudioBusMeterTextColor : FSlateColor::UseForeground())
					.OnDoubleClicked_Lambda([this, InRowData](const FGeometry& MyGeometry, const FPointerEvent& PointerEvent)
					{
#if WITH_EDITOR
						if (GEditor)
						{
							const TSharedPtr<IObjectDashboardEntry> ObjectData = StaticCastSharedPtr<IObjectDashboardEntry>(InRowData.ToSharedPtr());
							if (ObjectData.IsValid())
							{
								const TObjectPtr<UObject> Object = ObjectData->GetObject();
								if (Object && Object->IsAsset())
								{
									GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Object);
									return FReply::Handled();
								}
							}
						}
#endif // WITH_EDITOR

						return FReply::Unhandled();
					})
				];
		}

		return SNullWidget::NullWidget;
	}

	void FAudioBusDashboardViewFactory::ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason)
	{
		FilterByAudioBusName();
		FilterByAudioBusType();

		ReconcileAudioMeters();
	}

	TSharedRef<SWidget> FAudioBusDashboardViewFactory::MakeAudioBusTypeFilterWidget()
	{
		if (AudioBusTypes.IsEmpty())
		{
			AudioBusTypes.Emplace(MakeShared<FComboboxSelectionItem>(EAudioBusTypeComboboxSelection::AssetBased,    LOCTEXT("AudioBusDashboard_AudioBusTypeAssetBased",    "Asset")));
			AudioBusTypes.Emplace(MakeShared<FComboboxSelectionItem>(EAudioBusTypeComboboxSelection::CodeGenerated, LOCTEXT("AudioBusDashboard_AudioBusTypeCodeGenerated", "Code Generated")));
			AudioBusTypes.Emplace(MakeShared<FComboboxSelectionItem>(EAudioBusTypeComboboxSelection::All,           LOCTEXT("AudioBusDashboard_AudioBusTypeAll",           "All")));

			SelectedAudioBusType = AudioBusTypes[0];
		}

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 10.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Margin(FMargin(0.0, 2.0, 0.0, 0.0))
				.Text(LOCTEXT("AudioBusesDashboard_TypeFilterText", "Type Filter:"))
			]
			+ SHorizontalBox::Slot()
			.MaxWidth(2.0f)
			.Padding(0.0f, 10.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(EHorizontalAlignment::HAlign_Center)
			.Padding(0.0f, 10.0f, 0.0f, 0.0f)
			[
				SNew(SComboBox<TSharedPtr<FComboboxSelectionItem>>)
				.OptionsSource(&AudioBusTypes)
				.OnGenerateWidget_Lambda([this](const TSharedPtr<FComboboxSelectionItem>& AudioBusTypePtr)
				{
					const FText AudioBusTypeDisplayName = AudioBusTypePtr.IsValid() ? AudioBusTypePtr->Value /*DisplayName*/ : FText::GetEmpty();

					return SNew(STextBlock)
						.Text(AudioBusTypeDisplayName);
				})
				.OnSelectionChanged_Lambda([this](TSharedPtr<FComboboxSelectionItem> InSelectedAudioBusTypePtr, ESelectInfo::Type)
				{
					if (InSelectedAudioBusTypePtr.IsValid())
					{
						SelectedAudioBusType = InSelectedAudioBusTypePtr;
						UpdateFilterReason = EProcessReason::FilterUpdated;
					}
				})
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						const int32 FoundIndex = AudioBusTypes.Find(SelectedAudioBusType);
						if (AudioBusTypes.IsValidIndex(FoundIndex) && AudioBusTypes[FoundIndex].IsValid())
						{
							return AudioBusTypes[FoundIndex]->Value;
						}

						return FText::GetEmpty();
					})
				]
			];
	}

	TSharedRef<SWidget> FAudioBusDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		if (!DashboardWidget.IsValid())
		{
			FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
			AudioInsightsModule.GetTimingViewExtender().OnTimeControlMethodReset.AddSP(this, &FAudioBusDashboardViewFactory::HandleOnTimeControlMethodReset);

			SAssignNew(DashboardWidget, SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				MakeAudioBusTypeFilterWidget()
			]
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				FTraceTableDashboardViewFactory::MakeWidget(OwnerTab, SpawnTabArgs)
			];
		}
#if WITH_EDITOR
		else
		{
			if (AudioBusProvider.IsValid())
			{
				AudioBusProvider->RequestEntriesUpdate();
			}
		}
#endif // WITH_EDITOR

		// Reconcile audio meters (if any has been checked previously)
		ReconcileAudioMeters();

		return DashboardWidget->AsShared();
	}

	void FAudioBusDashboardViewFactory::SetAudioBusEnvelopeFollowerEnabled(const FAudioBusDashboardEntry& InAudioBusDashboardEntry, const bool bInEnabled)
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		if (bInEnabled)
		{
			CheckedAudioBuses.Emplace(InAudioBusDashboardEntry.AudioBusId);
			InAudioBusDashboardEntry.AudioMeterInfo->MeterColor = InAudioBusDashboardEntry.GetEntryColor();
			FAudioMeterProvider::OnAddAudioMeter.ExecuteIfBound(InAudioBusDashboardEntry.AudioBusId, InAudioBusDashboardEntry.AudioMeterInfo, InAudioBusDashboardEntry.GetDisplayName(), AudioBusMeterTextColor, NAME_None);
			FAudioMeterProvider::OnUserEnabledAudioMeter.ExecuteIfBound();

			TrackedAudioMeterInfos.Emplace(InAudioBusDashboardEntry.AudioBusId, &InAudioBusDashboardEntry.AudioMeterInfo.Get());
		}
		else
		{
			CheckedAudioBuses.Remove(InAudioBusDashboardEntry.AudioBusId);
			FAudioMeterProvider::OnRemoveAudioMeter.ExecuteIfBound(InAudioBusDashboardEntry.AudioBusId);

			TrackedAudioMeterInfos.Remove(InAudioBusDashboardEntry.AudioBusId);
		}
	}

	FMeterToggleState FAudioBusDashboardViewFactory::HandleGetMeterToggleState(const ::Audio::FDeviceId InDeviceId, const uint32 InEntryId) const
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		FMeterToggleState MeterToggleState;
		MeterToggleState.bIsEnabled = CheckedAudioBuses.Contains(InEntryId);

		const TSharedPtr<FAudioBusDashboardEntry>* const AudioBusEntry = FindAudioBusEntry(AudioBusProvider, InDeviceId, InEntryId);
		if (AudioBusEntry != nullptr && AudioBusEntry->IsValid())
		{
			MeterToggleState.Color = (*AudioBusEntry)->GetEntryColor();
		}

		return MeterToggleState;
	}

	void FAudioBusDashboardViewFactory::HandleSetMeterEnabled(const ::Audio::FDeviceId InDeviceId, const uint32 InEntryId, const bool bInEnabled)
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		const TSharedPtr<FAudioBusDashboardEntry>* const AudioBusEntry = FindAudioBusEntry(AudioBusProvider, InDeviceId, InEntryId);
		if (AudioBusEntry != nullptr && AudioBusEntry->IsValid())
		{
			SetAudioBusEnvelopeFollowerEnabled(**AudioBusEntry, bInEnabled);
		}
	}

	const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& FAudioBusDashboardViewFactory::GetColumns() const
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		auto CreateColumnData = []()
		{
			return TMap<FName, FTraceTableDashboardViewFactory::FColumnData>
			{
				{
					MeterColumnName,
					{
						.DisplayName       = MeterColumnDisplayName,
						.FixedWidth        = 30.0f,
						.Alignment         = EHorizontalAlignment::HAlign_Center,
						.HeaderRowIconName = "AudioInsights.Icon.MetersVertical",
						.HeaderRowTooltip  = MeterColumnTooltip,
						.bShowDisplayName  = false
					}
				},
				{
					"Active",
					{
						LOCTEXT("AudioBusDashboard_ActiveDisplayName", "Active"),
						[](const IDashboardDataViewEntry& InData) { return FText::GetEmpty(); },
						nullptr,	/* GetIconName */
						false,		/* bDefaultHidden */
						0.08f,		/* FillWidth */
						{},			/* FixedWidth */
						EHorizontalAlignment::HAlign_Center
					}
				},
				{
					"Name",
					{
						LOCTEXT("AudioBusDashboard_NameColumnDisplayName", "Name"),
						[](const IDashboardDataViewEntry& InData) { return CastEntry(InData).GetDisplayName(); },
						nullptr,	/* GetIconName */
						false,		/* bDefaultHidden */
						0.92f,		/* FillWidth */
						{},			/* FixedWidth */
						EHorizontalAlignment::HAlign_Left
					}
				}
			};
		};
		
		static const TMap<FName, FTraceTableDashboardViewFactory::FColumnData> ColumnData = CreateColumnData();
		
		return ColumnData;
	}

	void FAudioBusDashboardViewFactory::SortTable()
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		if (SortByColumn == "Active")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioBusDashboardEntry& AData = CastEntry(*A.Get());
					const FAudioBusDashboardEntry& BData = CastEntry(*B.Get());

					return !AData.bHasActivity && BData.bHasActivity;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioBusDashboardEntry& AData = CastEntry(*A.Get());
					const FAudioBusDashboardEntry& BData = CastEntry(*B.Get());

					return !BData.bHasActivity && AData.bHasActivity;
				});
			}
		}
		else if (SortByColumn == "Name")
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioBusDashboardEntry& AData = CastEntry(*A.Get());
					const FAudioBusDashboardEntry& BData = CastEntry(*B.Get());

					return AData.GetDisplayName().CompareToCaseIgnored(BData.GetDisplayName()) < 0;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioBusDashboardEntry& AData = CastEntry(*A.Get());
					const FAudioBusDashboardEntry& BData = CastEntry(*B.Get());

					return BData.GetDisplayName().CompareToCaseIgnored(AData.GetDisplayName()) < 0;
				});
			}
		}
	}

	bool FAudioBusDashboardViewFactory::IsColumnSortable(const FName& InColumnId) const
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

		return InColumnId != MeterColumnName;
	}

	void FAudioBusDashboardViewFactory::FilterByAudioBusName()
	{
		const FString FilterString = GetSearchFilterText().ToString();
		
		FTraceTableDashboardViewFactory::FilterEntries<FAudioBusTraceProvider>([&FilterString](const IDashboardDataViewEntry& Entry)
		{
			const FAudioBusDashboardEntry& AudioBusEntry = static_cast<const FAudioBusDashboardEntry&>(Entry);
			
			return AudioBusEntry.GetDisplayName().ToString().Contains(FilterString);
		});
	}

	void FAudioBusDashboardViewFactory::FilterByAudioBusType()
	{
		using namespace UE::Audio::Insights;
		using namespace FAudioBusDashboardViewFactoryPrivate;

		TArray<TSharedPtr<IDashboardDataViewEntry>> EntriesToFilterOut;

		const EAudioBusTypeComboboxSelection SelectedAudioBusTypeEnum = SelectedAudioBusType.IsValid()? SelectedAudioBusType->Key : EAudioBusTypeComboboxSelection::All;

		for (const TSharedPtr<IDashboardDataViewEntry>& Entry : DataViewEntries)
		{
			if (Entry.IsValid())
			{
				const FAudioBusDashboardEntry& AudioBusAssetDashboardEntry = CastEntry(*Entry);

				if (SelectedAudioBusTypeEnum != EAudioBusTypeComboboxSelection::All)
				{
					if ((SelectedAudioBusTypeEnum == EAudioBusTypeComboboxSelection::AssetBased    && AudioBusAssetDashboardEntry.AudioBusType != EAudioBusType::AssetBased) ||
						(SelectedAudioBusTypeEnum == EAudioBusTypeComboboxSelection::CodeGenerated && AudioBusAssetDashboardEntry.AudioBusType != EAudioBusType::CodeGenerated))
					{
						EntriesToFilterOut.Emplace(Entry);
					}
				}
			}
		}

		for (const TSharedPtr<IDashboardDataViewEntry>& Entry : EntriesToFilterOut)
		{
			DataViewEntries.Remove(Entry);
		}
	}

	void FAudioBusDashboardViewFactory::ReconcileAudioMeters()
	{
		using namespace FAudioBusDashboardViewFactoryPrivate;

#if WITH_EDITOR
		if (!AudioBusProvider.IsValid())
		{
			return;
		}
#endif // WITH_EDITOR

		// Diff the buses that should be metered against what's shown. Update the audio meters panel only on an actual change.
		TSet<uint32> MeteredAudioBusIds;
		MeteredAudioBusIds.Reserve(DataViewEntries.Num());

		for (const TSharedPtr<IDashboardDataViewEntry>& Entry : DataViewEntries)
		{
			if (!Entry.IsValid())
			{
				continue;
			}

			const FAudioBusDashboardEntry& AudioBusDashboardEntry = CastEntry(*Entry);
			const uint32 AudioBusId = AudioBusDashboardEntry.AudioBusId;

			if (!CheckedAudioBuses.Contains(AudioBusId))
			{
				continue;
			}

			MeteredAudioBusIds.Emplace(AudioBusId);

			const FAudioMeterInfo* MeterInfo = &AudioBusDashboardEntry.AudioMeterInfo.Get();
			const FAudioMeterInfo** TrackedAudioMeterInfo = TrackedAudioMeterInfos.Find(AudioBusId);

			AudioBusDashboardEntry.AudioMeterInfo->MeterColor = AudioBusDashboardEntry.GetEntryColor();

			if (TrackedAudioMeterInfo == nullptr)
			{
				FAudioMeterProvider::OnAddAudioMeter.ExecuteIfBound(AudioBusId, AudioBusDashboardEntry.AudioMeterInfo, AudioBusDashboardEntry.GetDisplayName(), AudioBusMeterTextColor, NAME_None);
				TrackedAudioMeterInfos.Emplace(AudioBusId, MeterInfo);
			}
			else if (*TrackedAudioMeterInfo != MeterInfo)
			{
				// Entry was rebuilt (scrub / time marker): rebind the meter to the new FAudioMeterInfo.
				FAudioMeterProvider::OnUpdateAudioMeterInfo.ExecuteIfBound(AudioBusId, AudioBusDashboardEntry.AudioMeterInfo, AudioBusDashboardEntry.GetDisplayName());
				*TrackedAudioMeterInfo = MeterInfo;
			}
		}

		for (auto It = TrackedAudioMeterInfos.CreateIterator(); It; ++It)
		{
			if (!MeteredAudioBusIds.Contains(It.Key()))
			{
				FAudioMeterProvider::OnRemoveAudioMeter.ExecuteIfBound(It.Key());
				It.RemoveCurrent();
			}
		}
	}

	void FAudioBusDashboardViewFactory::HandleOnAudioBusAdded(const uint32 InAudioBusId)
	{
		RequestListRefresh();
	}

	void FAudioBusDashboardViewFactory::HandleOnAudioBusRemoved(const uint32 InAudioBusId)
	{
		FAudioMeterProvider::OnRemoveAudioMeter.ExecuteIfBound(InAudioBusId);
		RequestListRefresh();
	}

	void FAudioBusDashboardViewFactory::HandleOnTimeMarkerUpdated()
	{
		RequestListRefresh();
	}

	void FAudioBusDashboardViewFactory::HandleOnTimeControlMethodReset()
	{
		RequestListRefresh();
	}

	void FAudioBusDashboardViewFactory::RequestListRefresh()
	{
		if (FilteredEntriesListView.IsValid())
		{
			FilteredEntriesListView->RequestListRefresh();
		}
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
