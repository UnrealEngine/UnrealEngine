// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationDashboardViewFactory.h"

#include "AudioInsightsStyle.h"
#include "AudioInsightsTraceModule.h"
#include "AudioInsightsTraceProviderBase.h"
#include "AudioModulationContributorsDashboardViewFactory.h"
#include "AudioModulationDestinationsDashboardViewFactory.h"
#include "AudioModulationInsightsCommands.h"
#include "AudioModulationInsightsSettings.h"
#include "AudioModulationInsightsStyle.h"
#include "AudioModulationViewUtils.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Views/ITypedTableView.h"
#include "IAudioInsightsModule.h"
#include "Internationalization/Text.h"
#include "Providers/AudioModulationTraceProvider.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITOR
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "IAudioModulation.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioModulationInsights"

namespace AudioModulationInsights
{
	namespace ModulationDashboardPrivate
	{
		// Builds the set of modulators the seed contributes to, following value-flow edges only (Generator/ControlBusMix -> ControlBus -> ParameterPatch).
		// Never traverses bus -> mix; that edge would wrongly reach sibling buses.
		TMap<FModulatorId, FReachableModulatorInfo> BuildReachableModulatorMap(const FAudioModulationTraceProvider& InProvider, const FAudioModulationDashboardEntry& InSeedEntry)
		{
			TMap<FModulatorId, FReachableModulatorInfo> ReachableModulators;
			ReachableModulators.Add(InSeedEntry.ModulatorId, { InSeedEntry.ModulatorType, InSeedEntry.DisplayName });

			const FAudioModulationTraceProvider::FDeviceData* const DeviceData = InProvider.FindFilteredDeviceData();
			if (DeviceData == nullptr)
			{
				return ReachableModulators;
			}

			TMap<FModulatorId, TArray<const FAudioModulationDashboardEntry*>> ContributorToTargets;

			// Iterate the existing device entries, building a map of contributor id -> entries it contributes to (excluding ControlBusMix targets)
			for (const auto& [ModulatorId, Entry] : *DeviceData)
			{
				if (!Entry.IsValid() || Entry->ModulatorType == EModulatorTraceType::ControlBusMix)
				{
					continue;
				}

				for (const FModulatorId ContributorId : Entry->ContributingModulatorIds)
				{
					// Note: A modulator can list the same contributor id more than once, so avoid duplicate edges
					ContributorToTargets.FindOrAdd(ContributorId).AddUnique(Entry.Get());
				}
			}

			// Starting from the seed, traverse downs it's contributors to build the final list of reachable modulators
			TArray<FModulatorId> PendingModulatorIds;
			PendingModulatorIds.Add(InSeedEntry.ModulatorId);

			for (int32 PendingIndex = 0; PendingIndex < PendingModulatorIds.Num(); ++PendingIndex)
			{
				const TArray<const FAudioModulationDashboardEntry*>* const Targets = ContributorToTargets.Find(PendingModulatorIds[PendingIndex]);
				if (Targets == nullptr)
				{
					continue;
				}

				for (const FAudioModulationDashboardEntry* const Target : *Targets)
				{
					if (!ReachableModulators.Contains(Target->ModulatorId))
					{
						ReachableModulators.Add(Target->ModulatorId, { Target->ModulatorType, Target->DisplayName });
						PendingModulatorIds.Add(Target->ModulatorId);
					}
				}
			}

			return ReachableModulators;
		}

#if WITH_EDITOR
#if ENABLE_AUDIO_DEBUG
		// Control Bus Mix debug solo & mute go through the audio device's modulation manager (as the Sounds dashboard's mute & solo go
		// through FAudioDebugger), reading & setting the live state rather than traced data
		IAudioModulationManager* FindModulationManager(const ::Audio::FDeviceId InDeviceId)
		{
			FAudioDeviceManager* const DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager)
			{
				return nullptr;
			}

			FAudioDevice* const AudioDevice = DeviceManager->GetAudioDeviceRaw(InDeviceId);
			if (!AudioDevice || !AudioDevice->IsModulationPluginEnabled())
			{
				return nullptr;
			}

			return AudioDevice->ModulationInterface.Get();
		}

		struct FMixDebugSoloMuteState
		{
			bool bIsSoloed = false;

			// Explicitly muted, or by another mix being soloed (which makes explicit mutes ignored)
			bool bIsMuted = false;
			bool bIsExplicitlyMuted = false;
		};

		FMixDebugSoloMuteState GetMixDebugSoloMuteState(const FAudioModulationDashboardEntry& InEntry)
		{
			const IAudioModulationManager* const Modulation = FindModulationManager(InEntry.DeviceId);
			if (!Modulation)
			{
				return { };
			}

			return
			{
				.bIsSoloed = Modulation->IsDebugBusMixSoloed(InEntry.ModulatorId),
				.bIsMuted = Modulation->IsDebugBusMixMuted(InEntry.ModulatorId),
				.bIsExplicitlyMuted = Modulation->IsDebugBusMixExplicitlyMuted(InEntry.ModulatorId)
			};
		}

		// Solo & mute only apply until the mix stops, so are still available while it releases after being deactivated
		bool CanSetMixDebugSoloMute(const FAudioModulationDashboardEntry& InEntry)
		{
			const IAudioModulationManager* const Modulation = FindModulationManager(InEntry.DeviceId);
			return Modulation && Modulation->CanSetDebugBusMixSoloMute(InEntry.ModulatorId);
		}

		// Matches Audio Insights' Submix dashboard mute & solo buttons
		TSharedRef<SWidget> CreateMixMuteSoloButton(const TSharedRef<UE::Audio::Insights::IDashboardDataViewEntry>& InRowData, const bool bInIsMute)
		{
			return SNew(SCheckBox)
				.Style(&UE::Audio::Insights::FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("SoundDashboard.MuteSoloButton"))
				.IsChecked(ECheckBoxState::Unchecked)
				.IsEnabled_Lambda([InRowData]()
				{
					return CanSetMixDebugSoloMute(FAudioModulationDashboardEntry::CastEntry(*InRowData));
				})
				.OnCheckStateChanged_Lambda([InRowData, bInIsMute](ECheckBoxState)
				{
					const FAudioModulationDashboardEntry& Entry = FAudioModulationDashboardEntry::CastEntry(*InRowData);
					IAudioModulationManager* const Modulation = FindModulationManager(Entry.DeviceId);
					if (!Modulation)
					{
						return;
					}

					// Toggles the explicit state
					if (bInIsMute)
					{
						Modulation->SetDebugBusMixMute(Entry.ModulatorId, !Modulation->IsDebugBusMixExplicitlyMuted(Entry.ModulatorId));
						return;
					}

					Modulation->SetDebugBusMixSolo(Entry.ModulatorId, !Modulation->IsDebugBusMixSoloed(Entry.ModulatorId));
				})
				[
					SNew(SImage)
					.Image(UE::Audio::Insights::FSlateStyle::Get().CreateIcon(bInIsMute ? "AudioInsights.Icon.SoundDashboard.Mute" : "AudioInsights.Icon.SoundDashboard.Solo").GetIcon())
					.ToolTipText_Lambda([InRowData, bInIsMute]()
					{
						const FAudioModulationDashboardEntry& Entry = FAudioModulationDashboardEntry::CastEntry(*InRowData);
						if (!CanSetMixDebugSoloMute(Entry))
						{
							return LOCTEXT("AudioModulation_SoloMuteInactiveTooltip", "Activate this mix to solo or mute it.");
						}

						const FMixDebugSoloMuteState State = GetMixDebugSoloMuteState(Entry);
						if (!bInIsMute)
						{
							return State.bIsSoloed
								? LOCTEXT("AudioModulation_UnsoloMixTooltip", "Soloed: while any mix is soloed, every other mix is muted. Click to unsolo.")
								: LOCTEXT("AudioModulation_SoloMixTooltip", "Solo this mix: while any mix is soloed, every other mix is muted.");
						}

						if (!State.bIsMuted)
						{
							return State.bIsExplicitlyMuted
								? LOCTEXT("AudioModulation_MuteIgnoredTooltip", "Explicitly muted, but ignored while a mix is soloed. Click to unmute.")
								: LOCTEXT("AudioModulation_MuteMixTooltip", "Mute this mix: it remains active but is not applied. Ignored while any mix is soloed.");
						}

						return State.bIsExplicitlyMuted
							? LOCTEXT("AudioModulation_UnmuteMixTooltip", "Explicitly muted: active but not applied. Click to remove the mute (it stays muted while another mix is soloed).")
							: LOCTEXT("AudioModulation_MutedBySoloTooltip", "Muted due to another mix being soloed: active but not applied.");
					})
					.ColorAndOpacity_Lambda([InRowData, bInIsMute]()
					{
						// As in the Signal Flow graph: muted (explicitly or by another mix's solo) is solid, and an explicit mute ignored due to a solo is dimmed
						const FMixDebugSoloMuteState State = GetMixDebugSoloMuteState(FAudioModulationDashboardEntry::CastEntry(*InRowData));
						if (!bInIsMute)
						{
							return State.bIsSoloed ? FStyleColors::AccentYellow : FStyleColors::White25;
						}

						if (State.bIsMuted)
						{
							return FStyleColors::AccentBlue;
						}

						return State.bIsExplicitlyMuted ? FSlateColor(FStyleColors::AccentBlue.GetSpecifiedColor().CopyWithNewOpacity(ImpliedMuteSoloAlpha)) : FStyleColors::White25;
					})
				];
		}

		TSharedRef<SWidget> CreateClearMixMuteSoloButton()
		{
			return SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
				.ToolTipText(LOCTEXT("AudioModulation_ClearMixMutesAndSolosTooltip", "Clears the debug solo & mute state of all Control Bus Mixes."))
				.OnClicked_Lambda([]()
				{
					if (FAudioDeviceManager* const DeviceManager = FAudioDeviceManager::Get())
					{
						DeviceManager->IterateOverAllDevices([](::Audio::FDeviceId InDeviceId, FAudioDevice* InAudioDevice)
						{
							if (IAudioModulationManager* const Modulation = FindModulationManager(InDeviceId))
							{
								Modulation->ClearDebugBusMixSoloAndMute();
							}
						});
					}

					return FReply::Handled();
				})
				[
					UE::Audio::Insights::FSlateStyle::Get().CreateButtonContentWidget("AudioInsights.Icon.SoundDashboard.Reset", LOCTEXT("AudioModulation_ClearMixMutesAndSolosText", "Clear All Mix Mutes/Solos"), "SmallButtonText")
				];
		}
#endif // ENABLE_AUDIO_DEBUG
#endif // WITH_EDITOR
	} // namespace ModulationDashboardPrivate

	FAudioModulationDashboardViewFactory::FAudioModulationDashboardViewFactory()
	{
		IAudioInsightsModule& InsightsModule = IAudioInsightsModule::GetChecked();
		IAudioInsightsTraceModule& InsightsTraceModule = InsightsModule.GetTraceModule();

		ContributorsDashboard = MakeShared<FAudioModulationContributorsDashboardViewFactory>();
		ensure(ContributorsDashboard.IsValid());

		DestinationsDashboard = MakeShared<FAudioModulationDestinationsDashboardViewFactory>();
		ensure(DestinationsDashboard.IsValid());

		AudioModulationProvider = MakeShared<FAudioModulationTraceProvider>();
		ensure(AudioModulationProvider.IsValid());

		InsightsTraceModule.AddTraceProvider(StaticCastSharedPtr<UE::Audio::Insights::FTraceProviderBase>(AudioModulationProvider));

		Providers =
		{
			AudioModulationProvider
		};

		FAudioModulationInsightsCommands::Register();

		BindCommands();
	}

	FAudioModulationDashboardViewFactory::~FAudioModulationDashboardViewFactory()
	{
#if WITH_EDITOR
		UAudioModulationInsightsSettings::OnSettingsChanged.Remove(OnSettingsChangedHandle);
#endif // WITH_EDITOR

		FAudioModulationInsightsCommands::Unregister();
	}

	FName FAudioModulationDashboardViewFactory::GetName() const
	{
		return "Modulation";
	}

	FText FAudioModulationDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioInsights_ModulationAudioModulation_DisplayName", "Modulation");
	}

	void FAudioModulationDashboardViewFactory::ProcessEntries(UE::Audio::Insights::FTraceTableDashboardViewFactory::EProcessReason Reason)
	{
		UpdateContributorWatchWindow();
		FilterByModulatorName();
		FilterByModulatorType();

		if (IsModulatorSelected())
		{
			const bool bSelectedEntryVisible = DataViewEntries.ContainsByPredicate([this](const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& Entry)
			{
				const FAudioModulationDashboardEntry& AudioModulationEntry = FAudioModulationDashboardEntry::CastEntry(*Entry);
				return (AudioModulationEntry.ModulatorId == SelectedModulatorId);
			});

			if (!bSelectedEntryVisible)
			{
				ResetSelectedModulatorId();

				if (FilteredEntriesListView.IsValid())
				{
					FilteredEntriesListView->ClearHighlightedItems();
				}

				if (ContributorsDashboard)
				{
					ContributorsDashboard->ResetEntries();
				}

				if (DestinationsDashboard.IsValid())
				{
					DestinationsDashboard->ResetEntries();
				}
			}
		}
	}
	
	void FAudioModulationDashboardViewFactory::UpdateContributorWatchWindow()
	{
		if (FilteredEntriesListView.IsValid())
		{
			FilteredEntriesListView->ClearHighlightedItems();
		}

		if (!ContributorsDashboard)
		{
			return;
		}

		TSharedPtr<FAudioModulationDashboardEntry> SelectedAudioModulationEntry = AudioModulationProvider->FindEntry(SelectedModulatorId);

		if (!SelectedAudioModulationEntry)
		{
			ResetSelectedModulatorId();
			ContributorsDashboard->ResetEntries();

			if (DestinationsDashboard.IsValid())
			{
				DestinationsDashboard->ResetEntries();
			}

			return;
		}
		
		ContributingEntries.Reset();
		ContributingEntries.Emplace(SelectedAudioModulationEntry);

		ensure(SelectedAudioModulationEntry->ContributingModulatorIds.Num() == SelectedAudioModulationEntry->ContributingModulatorValues.Num());

		const int32 MinNumContributors = FMath::Min(SelectedAudioModulationEntry->ContributingModulatorIds.Num(), SelectedAudioModulationEntry->ContributingModulatorValues.Num());

		for (int32 ContributingModulatorIndex = 0; ContributingModulatorIndex < MinNumContributors; ++ContributingModulatorIndex)
		{
			const FModulatorId ContributorModulatorId = SelectedAudioModulationEntry->ContributingModulatorIds[ContributingModulatorIndex];

			// Note: Filtering affects the DataViewEntries/FilteredEntriesListView. Therefore we must search for the contributing modulator within the unfiltered provider container
			// E.g. Filter set to Control Buses, clicking a Control Bus, we still want to be able to find all the contributors such as generators
			// DataViewEntries/FilteredEntriesListView will have filtered out the generators, but the Provider will still have a full record of all Modulators
			TSharedPtr<FAudioModulationDashboardEntry> ContributorEntry = AudioModulationProvider->FindEntry(ContributorModulatorId);

			if (!ContributorEntry)
			{
				continue;
			}

			if (FilteredEntriesListView.IsValid())
			{
				FilteredEntriesListView->SetItemHighlighted(ContributorEntry, true);
			}

			ContributorEntry->ContributingValue = SelectedAudioModulationEntry->ContributingModulatorValues[ContributingModulatorIndex];

			/*
			* Note: It's possible for a modulator to contain many instances of the same contributor
			* E.g. A Control Bus can have generator LFO_1 listed more than once
			* E.g. A Parameter Patch can have multiple instances of the same Control Bus
			* Therefore we must make a copy of already existing entries, rather than adding multiple instances of the same shared pointer
			* This also prevents a crash when DataViewEntries contains 2 or more instances of the same shared pointer
			*/
			if (ContributingEntries.ContainsByPredicate([ContributorModulatorId](const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& ExistingEntry)
				{
					const FAudioModulationDashboardEntry& ExistingAudioModulationEntry = FAudioModulationDashboardEntry::CastEntry(*ExistingEntry);
					return (ExistingAudioModulationEntry.ModulatorId == ContributorModulatorId);
				}))
			{
				const FAudioModulationDashboardEntry AudioModulationEntryToCopy = FAudioModulationDashboardEntry::CastEntry(*ContributorEntry.Get());
				TSharedPtr<FAudioModulationDashboardEntry> AudioModulationEntryCopy = MakeShared<FAudioModulationDashboardEntry>(AudioModulationEntryToCopy);
				ContributingEntries.Emplace(AudioModulationEntryCopy);
			}
			else
			{
				ContributingEntries.Emplace(ContributorEntry);
			}
		}

		ContributorsDashboard->UpdateEntries(ContributingEntries);

		if (DestinationsDashboard.IsValid())
		{
			DestinationsDashboard->SetWatchedModulatorEntry(
				SelectedAudioModulationEntry,
				ModulationDashboardPrivate::BuildReachableModulatorMap(*AudioModulationProvider, *SelectedAudioModulationEntry)
			);
		}
	}

	void FAudioModulationDashboardViewFactory::FilterByModulatorName()
	{
		const FString FilterString = GetSearchFilterText().ToString();
		FTraceTableDashboardViewFactory::FilterEntries<FAudioModulationTraceProvider>([&FilterString](const UE::Audio::Insights::IDashboardDataViewEntry& Entry)
		{
			const FAudioModulationDashboardEntry& AudioModulationEntry = FAudioModulationDashboardEntry::CastEntry(Entry);

			return AudioModulationEntry.DisplayName.Contains(FilterString);
		});
	}

	void FAudioModulationDashboardViewFactory::FilterByModulatorType()
	{
		TArray<TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>> EntriesToFilterOut;

		const EModulatorTraceType ComboBoxSelectedModulatorTypesEnum = ComboBoxSelectedModulatorTypes.IsValid() ? ComboBoxSelectedModulatorTypes->Key : EModulatorTraceType::COUNT;

		for (const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& Entry : DataViewEntries)
		{
			if (Entry.IsValid())
			{
				const FAudioModulationDashboardEntry& AudioModulationEntry = FAudioModulationDashboardEntry::CastEntry(*Entry);

				if (ComboBoxSelectedModulatorTypesEnum != EModulatorTraceType::COUNT)
				{
					if ((ComboBoxSelectedModulatorTypesEnum == EModulatorTraceType::ControlBus && AudioModulationEntry.ModulatorType != EModulatorTraceType::ControlBus) ||
						(ComboBoxSelectedModulatorTypesEnum == EModulatorTraceType::ControlBusMix && AudioModulationEntry.ModulatorType != EModulatorTraceType::ControlBusMix) ||
						(ComboBoxSelectedModulatorTypesEnum == EModulatorTraceType::Generator && AudioModulationEntry.ModulatorType != EModulatorTraceType::Generator) ||
						(ComboBoxSelectedModulatorTypesEnum == EModulatorTraceType::ParameterPatch && AudioModulationEntry.ModulatorType != EModulatorTraceType::ParameterPatch))
					{
						EntriesToFilterOut.Emplace(Entry);
					}
				}
			}
		}

		for (const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& Entry : EntriesToFilterOut)
		{
			DataViewEntries.Remove(Entry);
		}
	}

	FSlateIcon FAudioModulationDashboardViewFactory::GetIcon() const
	{
		return FAudioModulationInsightsStyle::Get().CreateIcon("ControlBusMix");
	}

	UE::Audio::Insights::EDefaultDashboardTabStack FAudioModulationDashboardViewFactory::GetDefaultTabStack() const
	{
		return UE::Audio::Insights::EDefaultDashboardTabStack::Analysis;
	}

	TSharedRef<SWidget> FAudioModulationDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		TSharedRef<SWidget> TableDashboardWidget = UE::Audio::Insights::FTraceTableDashboardViewFactory::MakeWidget(OwnerTab, SpawnTabArgs);
		TSharedRef<SWidget> ContributorsDashboardWidget = ContributorsDashboard->MakeWidget(OwnerTab, SpawnTabArgs);
		TSharedRef<SWidget> DestinationsDashboardWidget = DestinationsDashboard->MakeWidget(OwnerTab, SpawnTabArgs);

		if (FilteredEntriesListView.IsValid())
		{
			FilteredEntriesListView->SetSelectionMode(ESelectionMode::SingleToggle);
		}

		if (HeaderRowWidget.IsValid())
		{
			VisibleColumnsSettingsMenu = MakeShared<UE::Audio::Insights::FVisibleColumnsSettingsMenu<FAudioModulationVisibleColumns>>(HeaderRowWidget.ToSharedRef(), GetDefault<UAudioModulationInsightsSettings>()->ModulatorsVisibleColumns);

			VisibleColumnsSettingsMenu->OnVisibleColumnsSettingsUpdated.AddSPLambda(this, [this]()
			{
				// Persist the column visibility state
				UAudioModulationInsightsSettings* const Settings = GetMutableDefault<UAudioModulationInsightsSettings>();
				VisibleColumnsSettingsMenu->WriteToSettings(Settings->ModulatorsVisibleColumns);
				Settings->SavePropertyToConfigFile(GET_MEMBER_NAME_CHECKED(UAudioModulationInsightsSettings, ModulatorsVisibleColumns));
			});

			SyncVisibleColumnsFromSettings();
		}

#if WITH_EDITOR
		// Keep the live views in sync with edits made in the Editor Preferences panel
		if (!OnSettingsChangedHandle.IsValid())
		{
			OnSettingsChangedHandle = UAudioModulationInsightsSettings::OnSettingsChanged.AddSP(this, &FAudioModulationDashboardViewFactory::HandleSettingsChanged);
		}
#endif // WITH_EDITOR

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				SNew(SHorizontalBox)
				// Modulator type filter
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeModulatorTypeFilterWidget()
				]

				// Empty spacing
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)

#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
				// Clear mix solos & mutes button
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Bottom)
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					ModulationDashboardPrivate::CreateClearMixMuteSoloButton()
				]
#endif // WITH_EDITOR && ENABLE_AUDIO_DEBUG

				// Settings button
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Bottom)
				[
					UE::Audio::Insights::FTraceTableDashboardViewFactory::CreateSettingsButtonWidget()
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor::Black)
				[
					SNew(SSpacer)
					.Size(FVector2D(0.0f, 0.1f))
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				// Dashboard and contributors dashboard
				SNew(SSplitter)
					.Orientation(Orient_Horizontal)
					+ SSplitter::Slot()
					.Value(0.5f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						[
							TableDashboardWidget
						]
					]
					+ SSplitter::Slot()
					.Value(0.5f)
					[
						SNew(SVerticalBox)
						.Visibility_Lambda([this]()
						{
							return IsContributorWindowVisible() ? EVisibility::Visible : EVisibility::Collapsed;
						})
						+ SVerticalBox::Slot()
						[
							// Contributors and destinations dashboards
							SNew(SSplitter)
							.Orientation(Orient_Vertical)

							+ SSplitter::Slot()
							.Value(0.5f)
							[
								ContributorsDashboardWidget
							]

							+ SSplitter::Slot()
							.Value(0.5f)
							[
								DestinationsDashboardWidget
							]
						]
					]
			];
	}

	const TMap<FName, UE::Audio::Insights::FTraceTableDashboardViewFactory::FColumnData>& FAudioModulationDashboardViewFactory::GetColumns() const
	{
		auto CreateColumnData = []()
		{
			using namespace UE::Audio::Insights;

			return TMap<FName, FTraceTableDashboardViewFactory::FColumnData>
			{
				{
					ModulatorColumnNames::ModulatorIDColumnName,
					MakeIDColumnData()
				},
				{
					ModulatorColumnNames::ModulatorNameColumnName,
					MakeNameColumnData()
				},
				{
					ModulatorColumnNames::ModulatorTypeColumnName,
					MakeTypeColumnData()
				},
				{
					ModulatorColumnNames::ModulatorValueColumnName,
					{
						LOCTEXT("AudioModulation_ModulatorValueColumnName", "Modulator Value"),
						[](const IDashboardDataViewEntry& InData) 
						{
							const FAudioModulationDashboardEntry& CastedInData = FAudioModulationDashboardEntry::CastEntry(InData);
							if (CastedInData.ModulatorType == EModulatorTraceType::ControlBusMix)
							{
								return FText() /* LOCTEXT("AudioModulation_ModulatorValueBusMix", "") */;
							}
							
							return FText::AsNumber(CastedInData.Value, FSlateStyle::Get().GetLinearVolumeFloatFormat()); 
						},
						nullptr	/* GetIconName */,
						false /* bDefaultHidden */,
						0.15f /* FillWidth */
					}
				},
				{
					ModulatorColumnNames::ModulatorBypassedColumnName,
					MakeBypassedColumnData()
				},
#if WITH_EDITOR
				{
					ModulatorColumnNames::ModulatorSoloedColumnName,
					MakeSoloedColumnData()
				},
				{
					ModulatorColumnNames::ModulatorMutedColumnName,
					MakeMutedColumnData()
				},
#endif // WITH_EDITOR
				{
					ModulatorColumnNames::ModulatorAssetColumnName,
					MakeAssetColumnData()
				}
			};
		};
		static const TMap<FName, FTraceTableDashboardViewFactory::FColumnData> ColumnData = CreateColumnData();
		return ColumnData;
	}

	TSharedRef<SWidget> FAudioModulationDashboardViewFactory::GenerateWidgetForColumn(TSharedRef<UE::Audio::Insights::IDashboardDataViewEntry> InRowData, const FName& InColumnName)
	{
#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
		// Mix debug solo & mute are editor only toggle buttons, reading & setting the live state (as with the Sounds dashboard's mute & solo)
		const bool bIsSoloColumn = (InColumnName == ModulatorColumnNames::ModulatorSoloedColumnName);
		const bool bIsMuteColumn = (InColumnName == ModulatorColumnNames::ModulatorMutedColumnName);
		if (bIsSoloColumn || bIsMuteColumn)
		{
			if (FAudioModulationDashboardEntry::CastEntry(*InRowData).ModulatorType != EModulatorTraceType::ControlBusMix)
			{
				return SNullWidget::NullWidget;
			}

			return ModulationDashboardPrivate::CreateMixMuteSoloButton(InRowData, bIsMuteColumn);
		}
#endif // WITH_EDITOR && ENABLE_AUDIO_DEBUG

		return UE::Audio::Insights::FTraceObjectTableDashboardViewFactory::GenerateWidgetForColumn(InRowData, InColumnName);
	}

	ETextJustify::Type FAudioModulationDashboardViewFactory::GetColumnJustification(const FName& InColumnId) const
	{
		return InColumnId == ModulatorColumnNames::ModulatorNameColumnName ? GetDefault<UAudioModulationInsightsSettings>()->NameJustification.GetValue() : ETextJustify::Left;
	}

	TOptional<ETextOverflowPolicy> FAudioModulationDashboardViewFactory::GetColumnOverflowPolicy(const FName& InColumnId) const
	{
		return IsModulatorEllipsisColumn(InColumnId) ? ETextOverflowPolicy::Ellipsis : TOptional<ETextOverflowPolicy>();
	}

	TSharedRef<SWidget> FAudioModulationDashboardViewFactory::OnGetSettingsMenuContent()
	{
		FMenuBuilder MenuBuilder(false /*bShouldCloseWindowAfterMenuSelection*/, nullptr /*InCommandList*/);

		MenuBuilder.BeginSection("AudioModulationSettingActions", LOCTEXT("AudioModulation_Settings_HeaderText", "Settings"));
		{
			// Name Justification toggle
			MenuBuilder.AddMenuEntry(
				FUIAction(),
				SNew(SHorizontalBox)

				// Label
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Margin(FMargin(0.0f, 4.0f, 5.0f, 0.0f))
					.Text(LOCTEXT("AudioModulation_NameJustification_Text", "Name Justification"))
				]

				// Justification control
				+ SHorizontalBox::Slot()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				.AutoWidth()
				[
					SNew(SSegmentedControl<ETextJustify::Type>)
					.OnValueChanged_Lambda([this](ETextJustify::Type InValue)
					{
						UAudioModulationInsightsSettings* const Settings = GetMutableDefault<UAudioModulationInsightsSettings>();
						Settings->NameJustification = InValue;
						Settings->SavePropertyToConfigFile(GET_MEMBER_NAME_CHECKED(UAudioModulationInsightsSettings, NameJustification));
					})
					.Value_Lambda([]()
					{
						return GetDefault<UAudioModulationInsightsSettings>()->NameJustification.GetValue();
					})

					// Left justify
					+ SSegmentedControl<ETextJustify::Type>::Slot(ETextJustify::Left)
					.Text(LOCTEXT("AudioModulation_NameJustification_Left_Text", "Left"))
					.ToolTip(LOCTEXT("AudioModulation_NameJustification_Left_ToolTipText", "Left-justify names; long names clip on the right."))

					// Right justify
					+ SSegmentedControl<ETextJustify::Type>::Slot(ETextJustify::Right)
					.Text(LOCTEXT("AudioModulation_NameJustification_Right_Text", "Right"))
					.ToolTip(LOCTEXT("AudioModulation_NameJustification_Right_ToolTipText", "Right-justify names so the meaningful tail stays visible when the column is narrow."))
				],
				NAME_None /*InExtensionHook*/,
				LOCTEXT("AudioModulation_NameJustification_ToolTipText", "Switches text justification of the name columns in the Modulation tables between left and right."),
				EUserInterfaceActionType::CollapsedButton
			);

			// Volume Display Mode toggle
			MenuBuilder.AddMenuEntry(
				FUIAction(),
				SNew(SHorizontalBox)

				// Label
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Margin(FMargin(0.0f, 4.0f, 5.0f, 0.0f))
					.Text(LOCTEXT("AudioModulation_VolumeDisplayMode_Text", "Volume Display Mode"))
				]

				// Display mode control
				+ SHorizontalBox::Slot()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				.AutoWidth()
				[
					SNew(SSegmentedControl<EAudioAmplitudeDisplayMode>)
					.OnValueChanged_Lambda([this](EAudioAmplitudeDisplayMode InValue)
					{
						UAudioModulationInsightsSettings* const Settings = GetMutableDefault<UAudioModulationInsightsSettings>();
						Settings->VolumeDisplayMode = InValue;
						Settings->SavePropertyToConfigFile(GET_MEMBER_NAME_CHECKED(UAudioModulationInsightsSettings, VolumeDisplayMode));

						RefreshAllTableViews();
					})
					.Value_Lambda([]()
					{
						return GetDefault<UAudioModulationInsightsSettings>()->VolumeDisplayMode;
					})

					// Decibels mode
					+ SSegmentedControl<EAudioAmplitudeDisplayMode>::Slot(EAudioAmplitudeDisplayMode::Decibels)
					.Text(LOCTEXT("AudioModulation_VolumeDisplayMode_dB_Text", "dB"))
					.ToolTip(LOCTEXT("AudioModulation_VolumeDisplayMode_dB_ToolTipText", "Displays volume values in decibels."))

					// Linear mode
					+ SSegmentedControl<EAudioAmplitudeDisplayMode>::Slot(EAudioAmplitudeDisplayMode::Linear)
					.Text(LOCTEXT("AudioModulation_VolumeDisplayMode_Linear_Text", "Lin"))
					.ToolTip(LOCTEXT("AudioModulation_VolumeDisplayMode_Linear_ToolTipText", "Displays volume values in linear scale."))
				],
				NAME_None /*InExtensionHook*/,
				LOCTEXT("AudioModulation_VolumeDisplayMode_ToolTipText", "Switches the volume value display mode of the Destinations table between decibels or linear scale."),
				EUserInterfaceActionType::CollapsedButton
			);

			// Modulators visible columns
			MenuBuilder.AddSubMenu(
				LOCTEXT("AudioModulation_Settings_ModulatorsVisibleColumns", "Modulators Visible Columns"),
				LOCTEXT("AudioModulation_Settings_ModulatorsVisibleColumnsTooltip", "Show/hide columns in the main Modulation table"),
				FNewMenuDelegate::CreateSP(this, &FAudioModulationDashboardViewFactory::BuildVisibleColumnsMenuContent)
			);

			// Contributors visible columns
			if (ContributorsDashboard.IsValid())
			{
				MenuBuilder.AddSubMenu(
					LOCTEXT("AudioModulation_Settings_ContributorsVisibleColumns", "Contributors Visible Columns"),
					LOCTEXT("AudioModulation_Settings_ContributorsVisibleColumnsTooltip", "Show/hide columns in the Contributors table"),
					FNewMenuDelegate::CreateSP(ContributorsDashboard.ToSharedRef(), &FAudioModulationContributorsDashboardViewFactory::BuildVisibleColumnsMenuContent)
				);
			}

			// Destinations visible columns
			if (DestinationsDashboard.IsValid())
			{
				MenuBuilder.AddSubMenu(
					LOCTEXT("AudioModulation_Settings_DestinationsVisibleColumns", "Destinations Visible Columns"),
					LOCTEXT("AudioModulation_Settings_DestinationsVisibleColumnsTooltip", "Show/hide columns in the Destinations table"),
					FNewMenuDelegate::CreateSP(DestinationsDashboard.ToSharedRef(), &FAudioModulationDestinationsDashboardViewFactory::BuildVisibleColumnsMenuContent)
				);
			}
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	FText FAudioModulationDashboardViewFactory::OnGetSettingsMenuToolTip()
	{
		return LOCTEXT("AudioModulation_Settings_TooltipText", "Modulation dashboard settings");
	}

	TSharedRef<SWidget> FAudioModulationDashboardViewFactory::CreateSettingsButtonWidget()
	{
		// The settings button is placed in the modulator type filter row instead of the table toolbar
		return SNullWidget::NullWidget;
	}

	void FAudioModulationDashboardViewFactory::OnHiddenColumnsListChanged()
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->OnHiddenColumnsListChanged();
		}
	}

	void FAudioModulationDashboardViewFactory::BuildVisibleColumnsMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->BuildVisibleColumnsMenuContent(OutMenuBuilder);
		}
	}

	void FAudioModulationDashboardViewFactory::SyncVisibleColumnsFromSettings()
	{
		if (VisibleColumnsSettingsMenu.IsValid())
		{
			VisibleColumnsSettingsMenu->ReadFromSettings(GetDefault<UAudioModulationInsightsSettings>()->ModulatorsVisibleColumns);
		}
	}

	TSharedRef<SWidget> FAudioModulationDashboardViewFactory::MakeModulatorTypeFilterWidget()
	{
		if (ComboBoxModulatorTypes.IsEmpty())
		{
			ComboBoxModulatorTypes.Emplace(MakeShared<FComboBoxSelectionItem>(EModulatorTraceType::COUNT, LOCTEXT("AudioModulationComboBoxFilter_ModulatorTypeAll", "Modulator Type: All")));
			ComboBoxModulatorTypes.Emplace(MakeShared<FComboBoxSelectionItem>(EModulatorTraceType::ControlBus, LOCTEXT("AudioModulationComboBoxFilter_ModulatorTypeBus", "Modulator Type: Control Bus")));
			ComboBoxModulatorTypes.Emplace(MakeShared<FComboBoxSelectionItem>(EModulatorTraceType::ControlBusMix, LOCTEXT("AudioModulationComboBoxFilter_ModulatorTypeBusMix", "Modulator Type: Bus Mix")));
			ComboBoxModulatorTypes.Emplace(MakeShared<FComboBoxSelectionItem>(EModulatorTraceType::Generator, LOCTEXT("AudioModulationComboBoxFilter_ModulatorTypeGenerator", "Modulator Type: Generator")));
			ComboBoxModulatorTypes.Emplace(MakeShared<FComboBoxSelectionItem>(EModulatorTraceType::ParameterPatch, LOCTEXT("AudioModulationComboBoxFilter_ModulatorTypePatch", "Modulator Type: Parameter Patch")));

			ComboBoxSelectedModulatorTypes = ComboBoxModulatorTypes[0];
		}

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 10.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Margin(FMargin(0.0, 2.0, 0.0, 0.0))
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
				SNew(SComboBox<TSharedPtr<FComboBoxSelectionItem>>)
				.OptionsSource(&ComboBoxModulatorTypes)
				.OnGenerateWidget_Lambda([this](const TSharedPtr<FComboBoxSelectionItem>& ModulatingSourceTypePtr)
				{
					const FText ModulatingSourceTypeDisplayName = ModulatingSourceTypePtr.IsValid() ? ModulatingSourceTypePtr->Value /*DisplayName*/ : FText::GetEmpty();

					return SNew(STextBlock)
						.Text(ModulatingSourceTypeDisplayName);
				})
				.OnSelectionChanged_Lambda([this](TSharedPtr<FComboBoxSelectionItem> InComboBoxSelectedModulatorTypesPtr, ESelectInfo::Type)
				{
					if (InComboBoxSelectedModulatorTypesPtr.IsValid())
					{
						ComboBoxSelectedModulatorTypes = InComboBoxSelectedModulatorTypesPtr;
						UpdateFilterReason = EProcessReason::FilterUpdated;
					}
				})
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						const int32 FoundIndex = ComboBoxModulatorTypes.Find(ComboBoxSelectedModulatorTypes);
						if (ComboBoxModulatorTypes.IsValidIndex(FoundIndex) && ComboBoxModulatorTypes[FoundIndex].IsValid())
						{
							return ComboBoxModulatorTypes[FoundIndex]->Value;
						}

						return FText::GetEmpty();
					})
				]
			];
	}

	void FAudioModulationDashboardViewFactory::SortTable()
	{
		using namespace UE::Audio::Insights;

		if (SortByColumn == ModulatorColumnNames::ModulatorIDColumnName)
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return AData.ModulatorId < BData.ModulatorId;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return BData.ModulatorId < AData.ModulatorId;
				});
			}
		}
		else if (SortByColumn == ModulatorColumnNames::ModulatorNameColumnName)
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return AData.DisplayName.ToLower() < BData.DisplayName.ToLower();
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return BData.DisplayName.ToLower() < AData.DisplayName.ToLower();
				});
			}
		}
		else if (SortByColumn == ModulatorColumnNames::ModulatorTypeColumnName)
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return AData.ModulatorType < BData.ModulatorType;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return BData.ModulatorType < AData.ModulatorType;
				});
			}
		}
		else if (SortByColumn == ModulatorColumnNames::ModulatorValueColumnName)
		{
			if (SortMode == EColumnSortMode::Ascending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return AData.Value < BData.Value;
				});
			}
			else if (SortMode == EColumnSortMode::Descending)
			{
				DataViewEntries.Sort([](const TSharedPtr<IDashboardDataViewEntry>& A, const TSharedPtr<IDashboardDataViewEntry>& B)
				{
					const FAudioModulationDashboardEntry& AData = FAudioModulationDashboardEntry::CastEntry(*A.Get());
					const FAudioModulationDashboardEntry& BData = FAudioModulationDashboardEntry::CastEntry(*B.Get());

					return BData.Value < AData.Value;
				});
			}
		}
	}

	bool FAudioModulationDashboardViewFactory::IsColumnSortable(const FName& InColumnId) const
	{
#if WITH_EDITOR
		if (InColumnId == ModulatorColumnNames::ModulatorSoloedColumnName || InColumnId == ModulatorColumnNames::ModulatorMutedColumnName)
		{
			return false;
		}
#endif // WITH_EDITOR

		return true;
	}

	TSharedPtr<SWidget> FAudioModulationDashboardViewFactory::OnConstructContextMenu()
	{
#if WITH_EDITOR
		constexpr bool bShouldCloseWindowAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, CommandList);

		MenuBuilder.BeginSection("AudioModulationDashboardActions", LOCTEXT("AudioModulationActions_HeaderText", "Modulation Options"));
		{
			AddBrowseEditMenuEntries(MenuBuilder, FilteredEntriesListView);
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
#else
		return SNullWidget::NullWidget;
#endif // WITH_EDITOR
	}	

	FSlateColor FAudioModulationDashboardViewFactory::GetRowColor(const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& InRowDataPtr)
	{
		const FAudioModulationDashboardEntry& CastedInData = FAudioModulationDashboardEntry::CastEntry(*InRowDataPtr);
		if (CastedInData.ModulatorId == SelectedModulatorId)
		{
			return ModulatorColors::SelectedModulator;
		}

		if (IsContributorWindowVisible() && (ContributorsDashboard->GetSelectedModulatorId() == CastedInData.ModulatorId))
		{
			return ModulatorColors::SelectedContributor;
		}

		return ModulatorColors::Default;
	}

	FReply FAudioModulationDashboardViewFactory::OnDataRowKeyInput(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) const
	{
		return (CommandList && CommandList->ProcessCommandBindings(InKeyEvent)) ? FReply::Handled() : FReply::Unhandled();
	}

	void FAudioModulationDashboardViewFactory::OnSelectionChanged(TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo)
	{
		UE::Audio::Insights::FTraceObjectTableDashboardViewFactory::OnSelectionChanged(SelectedItem, SelectInfo);

		switch (SelectInfo)
		{
			// Note: Only call ResetSelectedModulatorId() for user interactions not via non-user calls with ESelectInfo::Type::Direct
			// This maintains our selection when interacting with other dashboards / scrubbing through the cache etc
			case ESelectInfo::Type::OnKeyPress:
			case ESelectInfo::Type::OnNavigation:
			case ESelectInfo::Type::OnMouseClick:
			{
				ResetSelectedModulatorId();
			} break;

			case ESelectInfo::Type::Direct: break;
		}

		if (SelectedItem.IsValid())
		{
			FAudioModulationDashboardEntry& AudioModulationEntry = FAudioModulationDashboardEntry::CastEntryMutable(*SelectedItem.Get());
			SelectedModulatorId = AudioModulationEntry.ModulatorId;

			if (ContributorsDashboard)
			{
				ContributorsDashboard->OnMainWindowModulatorSelectionChanged(SelectedModulatorId);
			}
		}

		// Note: Ensure the contributor watch window is updated on selection changed
		// Especially important when reading from the cache & our selection has changed but the cache time marker hasn't
		UpdateContributorWatchWindow();
	}

	bool FAudioModulationDashboardViewFactory::IsModulatorSelected() const
	{
		return (SelectedModulatorId != InvalidModulatorId);
	}

	bool FAudioModulationDashboardViewFactory::IsContributorWindowVisible() const
	{
		return (ContributorsDashboard && IsModulatorSelected());
	}

	void FAudioModulationDashboardViewFactory::ResetSelectedModulatorId()
	{
		SelectedModulatorId = InvalidModulatorId;

		if (ContributorsDashboard)
		{
			ContributorsDashboard->ResetSelectedModulatorId();
		}
	}

	void FAudioModulationDashboardViewFactory::RefreshAllTableViews()
	{
		RefreshFilteredEntriesListView();

		if (ContributorsDashboard.IsValid())
		{
			ContributorsDashboard->RefreshFilteredEntriesListView();
		}

		if (DestinationsDashboard.IsValid())
		{
			DestinationsDashboard->RefreshFilteredEntriesListView();
		}
	}

#if WITH_EDITOR
	void FAudioModulationDashboardViewFactory::HandleSettingsChanged()
	{
		RefreshAllTableViews();
		SyncVisibleColumnsFromSettings();

		if (ContributorsDashboard.IsValid())
		{
			ContributorsDashboard->SyncVisibleColumnsFromSettings();
		}

		if (DestinationsDashboard.IsValid())
		{
			DestinationsDashboard->SyncSearchFieldsFromSettings();
			DestinationsDashboard->SyncVisibleColumnsFromSettings();
		}
	}
#endif // WITH_EDITOR

	void FAudioModulationDashboardViewFactory::BindCommands()
	{
		CommandList = MakeShared<FUICommandList>();
		ensure(CommandList.IsValid());

		const FAudioModulationInsightsCommands& Commands = FAudioModulationInsightsCommands::Get();

#if WITH_EDITOR
		CommandList->MapAction(Commands.GetBrowseCommand(), FExecuteAction::CreateLambda([this]() { BrowseToAsset(); }));
		CommandList->MapAction(Commands.GetEditCommand(), FExecuteAction::CreateLambda([this]() { OpenAsset(); }));
#endif // WITH_EDITOR
	}
} // namespace AudioModulationInsights

#undef LOCTEXT_NAMESPACE
