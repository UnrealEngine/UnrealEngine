// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/OutputMeterDashboardViewFactory.h"

#include "Algo/Find.h"
#include "AudioDefines.h"
#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "DSP/Dsp.h"
#include "SAudioMeterWidget.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/SOverlay.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace FOutputMeterDashboardViewFactoryPrivate
	{
		const FOutputMeterDashboardEntry& CastEntry(const IDashboardDataViewEntry& InData)
		{
			return static_cast<const FOutputMeterDashboardEntry&>(InData);
		};
	} // namespace FOutputMeterDashboardViewFactoryPrivate


	FOutputMeterDashboardViewFactory::FOutputMeterDashboardViewFactory(TSharedRef<FSubmixDashboardViewFactory> SubmixDashboard)
		: FTraceDashboardViewFactoryBase()
		, SubmixProvider(SubmixDashboard->FindProvider<FSubmixTraceProvider>())
	{
		FTraceModule& AudioInsightsTraceModule = static_cast<FTraceModule&>(FAudioInsightsModule::GetChecked().GetTraceModule());

		OutputMeterProvider = MakeShared<FOutputMeterTraceProvider>();

		AudioInsightsTraceModule.AddTraceProvider(OutputMeterProvider);

		Providers = TArray<TSharedPtr<FTraceProviderBase>>
		{
			OutputMeterProvider
		};
	}

	EDefaultDashboardTabStack FOutputMeterDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::AudioAnalyzerRack;
	}

	FText FOutputMeterDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_DashboardsAnalyzerRackTab_DisplayName", "Analyzers");
	}

	FName FOutputMeterDashboardViewFactory::GetName() const
	{
		return "OutputMeter";
	}

	FSlateIcon FOutputMeterDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon");
	}

	void FOutputMeterDashboardViewFactory::InitLoudnessMeterWidgetView()
	{
		using namespace AudioWidgetsCore;

		// LoudnessScaleParams
		FLoudnessMeterWidgetView::FLoudnessScaleParams LoudnessScaleParams;

		LoudnessScaleParams.Range.BindLambda([this]() { return LoudnessMeterSettings.LoudnessScaleRange; });
		LoudnessScaleParams.OnRangeValueChanged.BindLambda([this](int32 Value) { LoudnessMeterSettings.LoudnessScaleRange = Value; });
		LoudnessScaleParams.OnRangeValueCommitted.BindLambda([this](int32 Value, ETextCommit::Type CommitType)
		{
			LoudnessMeterSettings.LoudnessScaleRange = Value;
		});

		LoudnessScaleParams.Offset.BindLambda([this]() { return LoudnessMeterSettings.LoudnessScaleOffset; });
		LoudnessScaleParams.OnOffsetValueChanged.BindLambda([this](int32 Value) { LoudnessMeterSettings.LoudnessScaleOffset = Value; });
		LoudnessScaleParams.OnOffsetValueCommitted.BindLambda([this](int32 Value, ETextCommit::Type CommitType)
		{
			LoudnessMeterSettings.LoudnessScaleOffset = Value;
		});

		LoudnessScaleParams.Target.BindLambda([this]() { return LoudnessMeterSettings.LoudnessScaleTarget; });
		LoudnessScaleParams.OnTargetValueChanged.BindLambda([this](int32 Value) { LoudnessMeterSettings.LoudnessScaleTarget = Value; });
		LoudnessScaleParams.OnTargetValueCommitted.BindLambda([this](int32 Value, ETextCommit::Type CommitType)
		{
			LoudnessMeterSettings.LoudnessScaleTarget = Value;
		});

		LoudnessScaleParams.TruePeakLimit.BindLambda([this]() { return LoudnessMeterSettings.TruePeakLimit; });
		LoudnessScaleParams.OnTruePeakLimitValueChanged.BindLambda([this](float Value) { LoudnessMeterSettings.TruePeakLimit = Value; });
		LoudnessScaleParams.OnTruePeakLimitValueCommitted.BindLambda([this](float Value, ETextCommit::Type CommitType)
		{
			LoudnessMeterSettings.TruePeakLimit = Value;
		});

		LoudnessScaleParams.TargetColor.BindLambda([this]() { return LoudnessMeterSettings.TargetColor; });
		LoudnessScaleParams.OnTargetColorChanged.BindLambda([this](FLinearColor NewColor) {	LoudnessMeterSettings.TargetColor = NewColor; });
		LoudnessScaleParams.OnResetTargetColorRequested.BindLambda([this]() { LoudnessMeterSettings.TargetColor = FLoudnessMeterWidgetView::GetDefaultTargetColor(); });

		LoudnessScaleParams.bRelativeScale.BindLambda([this]() { return LoudnessMeterSettings.bUseRelativeLoudnessScale; });
		LoudnessScaleParams.OnRelativeScaleToggleRequested.BindLambda([this]()
		{
			LoudnessMeterSettings.bUseRelativeLoudnessScale = !LoudnessMeterSettings.bUseRelativeLoudnessScale;
		});

		// ValuesDisplayOrderParams
		FLoudnessMeterWidgetView::FDisplayOrderParams ValuesDisplayOrderParams;

		ValuesDisplayOrderParams.PermutationIndex.BindLambda([this]() { return LoudnessMeterSettings.ValuesOrderingPermutation; });
		ValuesDisplayOrderParams.OnPermutationChanged.BindLambda([this](int32 NewPermutationIndex)
		{
			LoudnessMeterSettings.ValuesOrderingPermutation = NewPermutationIndex;
		});

		// MetersDisplayOrderParams
		FLoudnessMeterWidgetView::FDisplayOrderParams MetersDisplayOrderParams;

		MetersDisplayOrderParams.PermutationIndex.BindLambda([this]() { return LoudnessMeterSettings.MetersOrderingPermutation; });
		MetersDisplayOrderParams.OnPermutationChanged.BindLambda([this](int32 NewPermutationIndex)
		{
			LoudnessMeterSettings.MetersOrderingPermutation = NewPermutationIndex;
		});

		// LoudnessMetrics
		FLoudnessMeterWidgetView::FLoudnessMetric LoudnessMetrics[] =
		{
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, LongTermLoudness),
				.DisplayName = LOCTEXT("IntegratedLoudnessDisplayName", "Integrated"),
				.MeterMetric = EAudioMeterMetric::Loudness,
				.Value = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterResults.LongTermLoudness; }),
				.bShowValue = true,
				.bShowMeter = false,
			},
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, ShortTermLoudness),
				.DisplayName = LOCTEXT("ShortTermLoudnessDisplayName", "Short Term"),
				.MeterMetric = EAudioMeterMetric::Loudness,
				.Value = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterResults.ShortTermLoudness; }),
				.MaxValue = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterMaxResults.ShortTermLoudness; }),
				.bShowValue = false,
				.bShowMeter = true,
				.bHoldMaxForValue = false,
				.bHoldMaxForMeter = false,
				.OnClicked = FSimpleDelegate::CreateSPLambda(this, [this]() { LoudnessMeterMaxResults.ShortTermLoudness = MIN_VOLUME_DECIBELS; }),
			},
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, MomentaryLoudness),
				.DisplayName = LOCTEXT("MomentaryLoudnessDisplayName", "Momentary"),
				.MeterMetric = EAudioMeterMetric::Loudness,
				.Value = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterResults.MomentaryLoudness; }),
				.MaxValue = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterMaxResults.MomentaryLoudness; }),
				.bShowValue = false,
				.bShowMeter = true,
				.bHoldMaxForValue = false,
				.bHoldMaxForMeter = false,
				.OnClicked = FSimpleDelegate::CreateSPLambda(this, [this]() { LoudnessMeterMaxResults.MomentaryLoudness = MIN_VOLUME_DECIBELS; }),
			},
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, LoudnessRange),
				.DisplayName = LOCTEXT("LoudnessRangeDisplayName", "Range"),
				.MeterMetric = EAudioMeterMetric::Loudness,
				.Range = TAttribute<TOptional<FFloatInterval>>::CreateSPLambda(this, [this]() { return FFloatInterval{ LoudnessMeterResults.LoudnessRangeLowerBound, LoudnessMeterResults.LoudnessRangeUpperBound }; }),
				.bShowValue = true,
				.bShowMeter = false,
			},
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, TruePeak),
				.DisplayName = LOCTEXT("TruePeakDisplayName", "True Peak"),
				.MeterMetric = EAudioMeterMetric::Decibels,
				.Value = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterResults.TruePeakDb; }),
				.MaxValue = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]() { return LoudnessMeterMaxResults.TruePeakDb; }),
				.bShowValue = true,
				.bShowMeter = false,
				.bHoldMaxForValue = true,
				.bHoldMaxForMeter = true,
				.OnClicked = FSimpleDelegate::CreateSPLambda(this, [this]() { LoudnessMeterMaxResults.TruePeakDb = MIN_VOLUME_DECIBELS; })
			}
		};

		for (AudioWidgetsCore::FLoudnessMeterWidgetView::FLoudnessMetric& LoudnessMetric : LoudnessMetrics)
		{
			if (const FProperty* DisplayOptionsProperty = FLoudnessMeterSettings::StaticStruct()->FindPropertyByName(LoudnessMetric.Name))
			{
				// Show value
				LoudnessMetric.bShowValue.BindLambda([this, DisplayOptionsProperty]()
				{
					const FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					return DisplayOptions->bShowValue;
				});

				LoudnessMetric.OnShowValueToggleRequested.BindLambda([this, DisplayOptionsProperty]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bShowValue = !DisplayOptions->bShowValue;

					LoudnessMeterWidgetView.RefreshVisibleLoudnessMetrics();
				});

				LoudnessMetric.OnShowValueToggleFromDragDropRequested.BindLambda([this, DisplayOptionsProperty]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bShowValue = !DisplayOptions->bShowValue;

					if (DisplayOptions->bShowValue)
					{
						DisplayOptions->bHoldMaxForValue = DisplayOptions->bHoldMaxForMeter;
					}

					LoudnessMeterWidgetView.RefreshVisibleLoudnessMetrics();
				});

				// Show Meter
				LoudnessMetric.bShowMeter.BindLambda([this, DisplayOptionsProperty]()
				{
					const FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					return DisplayOptions->bShowMeter;
				});

				LoudnessMetric.OnShowMeterToggleRequested.BindLambda([this, DisplayOptionsProperty]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bShowMeter = !DisplayOptions->bShowMeter;

					LoudnessMeterWidgetView.RefreshVisibleLoudnessMetrics();
				});

				LoudnessMetric.OnShowMeterToggleFromDragDropRequested.BindLambda([this, DisplayOptionsProperty]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bShowMeter = !DisplayOptions->bShowMeter;

					if (DisplayOptions->bShowMeter)
					{
						DisplayOptions->bHoldMaxForMeter = DisplayOptions->bHoldMaxForValue;
					}

					LoudnessMeterWidgetView.RefreshVisibleLoudnessMetrics();
				});

				// Hold Max for Value
				LoudnessMetric.bHoldMaxForValue.BindLambda([this, DisplayOptionsProperty]()
				{
					const FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					return DisplayOptions->bHoldMaxForValue;
				});

				LoudnessMetric.OnHoldMaxForValueToggleRequested.BindLambda([this, DisplayOptionsProperty, LoudnessMetricName = LoudnessMetric.Name]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bHoldMaxForValue = !DisplayOptions->bHoldMaxForValue;
				});

				// Hold Max for Meter
				LoudnessMetric.bHoldMaxForMeter.BindLambda([this, DisplayOptionsProperty]()
				{
					const FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					return DisplayOptions->bHoldMaxForMeter;
				});

				LoudnessMetric.OnHoldMaxForMeterToggleRequested.BindLambda([this, DisplayOptionsProperty, LoudnessMetricName = LoudnessMetric.Name]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->bHoldMaxForMeter = !DisplayOptions->bHoldMaxForMeter;
				});

				// Color
				LoudnessMetric.Color.BindLambda([this, DisplayOptionsProperty]()
				{
					const FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					return DisplayOptions->Color;
				});

				LoudnessMetric.OnColorChanged.BindLambda([this, DisplayOptionsProperty](FLinearColor NewColor)
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->Color = NewColor;
				});

				LoudnessMetric.OnResetColorRequested.BindLambda([this, DisplayOptionsProperty]()
				{
					FLoudnessMeterDisplayOptions* DisplayOptions = DisplayOptionsProperty->ContainerPtrToValuePtr<FLoudnessMeterDisplayOptions>(&LoudnessMeterSettings);
					DisplayOptions->Color = FLoudnessMeterWidgetView::GetDefaultMeterColor();
				});
			}
		}

		LoudnessMeterWidgetView.InitLoudnessScale(LoudnessScaleParams);
		LoudnessMeterWidgetView.InitValuesDisplayOrder(ValuesDisplayOrderParams);
		LoudnessMeterWidgetView.InitMetersDisplayOrder(MetersDisplayOrderParams);

		for (const FLoudnessMeterWidgetView::FLoudnessMetric& LoudnessMetric : LoudnessMetrics)
		{
			LoudnessMeterWidgetView.AddLoudnessMetric(LoudnessMetric);
		}
	}

	TSharedRef<SWidget> FOutputMeterDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		if (!bIsLoudnessMeterInitialized)
		{
			InitLoudnessMeterWidgetView();
			bIsLoudnessMeterInitialized = true;
		}

		return SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SColorBlock)
				.Color(FSlateStyle::Get().GetColor("AudioInsights.Analyzers.BackgroundColor"))
			]
			+ SOverlay::Slot()
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				.ResizeMode(ESplitterResizeMode::Fill)
				.PhysicalSplitterHandleSize(4.0f)
				.HitDetectionSplitterHandleSize(6.0f)
				+ SSplitter::Slot()
				.Value(0.6f)
				[
					LoudnessMeterWidgetView.MakeWidget()
				]
				+ SSplitter::Slot()
				.Value(0.4f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Fill)
					[
						SNew(SAudioMeterWidget)
						.Orientation(EOrientation::Orient_Vertical)
						.BackgroundColor(FLinearColor::Transparent)
						.MeterBackgroundColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterBackgroundColor)
						.MeterValueColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterValueColor)
						.MeterPeakColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterPeakColor)
						.MeterClippingColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterClippingColor)
						.MeterScaleColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterScaleColor)
						.MeterScaleLabelColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterScaleLabelColor)
						.MeterChannelInfo(TAttribute<TArray<FAudioMeterChannelInfo>>::CreateSP(this, &FOutputMeterDashboardViewFactory::GetAudioMeterChannelInfo))
					]
				]
			];
	}

	void FOutputMeterDashboardViewFactory::UpdateDataViewEntries()
	{
		const TSharedPtr<const FOutputMeterTraceProvider> Provider = FindProvider<const FOutputMeterTraceProvider>();
		if (Provider.IsValid())
		{
			if (const FOutputMeterTraceProvider::FDeviceData* DeviceData = Provider->FindFilteredDeviceData())
			{
				DataViewEntries.Reset();

				auto TransformEntry = [](const typename FOutputMeterTraceProvider::FEntryPair& Pair)
				{
					return StaticCastSharedPtr<IDashboardDataViewEntry>(Pair.Value);
				};

				Algo::Transform(*DeviceData, DataViewEntries, TransformEntry);
			}
			else
			{
				if (!DataViewEntries.IsEmpty())
				{
					DataViewEntries.Empty();
				}
			}
		}
	}

	void FOutputMeterDashboardViewFactory::UpdateAudioMeterInfo()
	{
		if (SubmixProvider.IsValid())
		{
			const uint64 LastUpdateId = SubmixProvider->GetLastUpdateId();

			if (ProcessedUpdateId != LastUpdateId)
			{
				if (const FSubmixTraceProvider::FDeviceData* DeviceData = SubmixProvider->FindFilteredDeviceData())
				{
					// Try and find the FSubmixDashboardEntry for the main submix with updated audio meter values
					const auto IsMainSubmixEntryPair = [](const FSubmixTraceProvider::FEntryPair& EntryPair) { return EntryPair.Value->IsMainSubmix(); };

					const FSubmixTraceProvider::FEntryPair* MainSubmixEntryPair = Algo::FindByPredicate(*DeviceData, IsMainSubmixEntryPair);

					TSharedPtr<FSubmixDashboardEntry> MainSubmixDashboardEntry = MainSubmixEntryPair ? MainSubmixEntryPair->Value : nullptr;

					if (MainSubmixDashboardEntry.IsValid())
					{
						AudioMeterInfo = MainSubmixDashboardEntry->AudioMeterInfo.Get();
					}
				}

				ProcessedUpdateId = LastUpdateId;
			}
		}
	}

	void FOutputMeterDashboardViewFactory::UpdateLoudnessValues()
	{
		if (!DataViewEntries.IsEmpty())
		{
			const FOutputMeterDashboardEntry& OutputMeterEntry = FOutputMeterDashboardViewFactoryPrivate::CastEntry(*DataViewEntries[0].Get());
			LoudnessMeterResults.LongTermLoudness  = OutputMeterEntry.LongTermLoudness;
			LoudnessMeterResults.ShortTermLoudness = OutputMeterEntry.ShortTermLoudness;
			LoudnessMeterResults.MomentaryLoudness = OutputMeterEntry.MomentaryLoudness;
			LoudnessMeterResults.LoudnessRangeLowerBound = OutputMeterEntry.LoudnessRangeLowerBound;
			LoudnessMeterResults.LoudnessRangeUpperBound = OutputMeterEntry.LoudnessRangeUpperBound;
			LoudnessMeterResults.TruePeakDb = OutputMeterEntry.TruePeakMaxValueDb;

			LoudnessMeterMaxResults.ShortTermLoudness = FMath::Max<float>(LoudnessMeterMaxResults.ShortTermLoudness, LoudnessMeterResults.ShortTermLoudness);
			LoudnessMeterMaxResults.MomentaryLoudness = FMath::Max<float>(LoudnessMeterMaxResults.MomentaryLoudness, LoudnessMeterResults.MomentaryLoudness);
			LoudnessMeterMaxResults.TruePeakDb        = FMath::Max<float>(LoudnessMeterMaxResults.TruePeakDb, LoudnessMeterResults.TruePeakDb);
		}
	}

	void FOutputMeterDashboardViewFactory::ProcessEntries(FTraceDashboardViewFactoryBase::EProcessReason Reason)
	{
		UpdateDataViewEntries();

		UpdateAudioMeterInfo();
		UpdateLoudnessValues();

		LoudnessMeterWidgetView.RefreshVisibleLoudnessMetrics();
	}

	TArray<FAudioMeterChannelInfo> FOutputMeterDashboardViewFactory::GetAudioMeterChannelInfo() const
	{
		TArray<FAudioMeterChannelInfo> MeterChannelInfo;

		if (!AudioMeterInfo.EnvelopeValues.IsEmpty())
		{
			MeterChannelInfo.Reserve(AudioMeterInfo.EnvelopeValues.Num());
			for (const float EnvelopeValue : AudioMeterInfo.EnvelopeValues)
			{
				MeterChannelInfo.Emplace(::Audio::ConvertToDecibels(EnvelopeValue), MIN_VOLUME_DECIBELS, MIN_VOLUME_DECIBELS);
			}
		}
		else
		{
			MeterChannelInfo.Reserve(AudioMeterInfo.NumChannels);
			while (MeterChannelInfo.Num() < AudioMeterInfo.NumChannels)
			{
				MeterChannelInfo.Emplace(MIN_VOLUME_DECIBELS, MIN_VOLUME_DECIBELS, MIN_VOLUME_DECIBELS);
			}
		}

		return MeterChannelInfo;
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
