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
		LoudnessMeterSettings.TruePeak.bShowValue = false;
		LoudnessMeterSettings.TruePeak.bShowMeter = true;

		FLoudnessMeterWidgetView::FLoudnessMetric LoudnessMetrics[] =
		{
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLoudnessMeterSettings, TruePeak),
				.DisplayName = LOCTEXT("TruePeakDisplayName", "True Peak"),
				.MeterMetric = EAudioMeterMetric::Decibels,
				.Value = TAttribute<TOptional<float>>::CreateSPLambda(this, [this]()
				{
					return TruePeakMaxValueDb;
				}),
				.OnClicked = FSimpleDelegate::CreateSPLambda(this, [this]() { TruePeakMaxValueDb = MIN_VOLUME_DECIBELS; })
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
					DisplayOptions->bShowValue = (!DisplayOptions->bShowValue) ? true : false;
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
					DisplayOptions->bShowMeter = (!DisplayOptions->bShowMeter) ? true : false;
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
			.Clipping(EWidgetClipping::ClipToBounds)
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
				.Clipping(EWidgetClipping::ClipToBounds)
				.PhysicalSplitterHandleSize(4.0f)
				.HitDetectionSplitterHandleSize(6.0f)
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					LoudnessMeterWidgetView.MakeWidget()
				]
				+ SSplitter::Slot()
				.Value(0.5f)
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
			TruePeakMaxValueDb = FMath::Max<float>(TruePeakMaxValueDb, OutputMeterEntry.TruePeakMaxValueDb);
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
