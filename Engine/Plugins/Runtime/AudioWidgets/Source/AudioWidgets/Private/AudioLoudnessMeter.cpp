// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioLoudnessMeter.h"

#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "FAudioLoudnessMeter"

namespace AudioWidgets
{
	const FAudioAnalyzerRackUnitTypeInfo FAudioLoudnessMeter::RackUnitTypeInfo
	{
		.TypeName = TEXT("FAudioLoudnessMeter"),
		.DisplayName = LOCTEXT("AudioLoudnessMeterDisplayName", "Loudness"),
		.OnMakeAudioAnalyzerRackUnit = FOnMakeAudioAnalyzerRackUnit::CreateStatic(&MakeRackUnit),
		.VerticalSizeCoefficient = 0.5f,
	};

	FAudioLoudnessMeter::FAudioLoudnessMeter(const FAudioLoudnessMeterParams& Params)
	{
		LoudnessMeterWidgetView.AddNumericValue(
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLKFSResults, IntegratedLoudness),
				.DisplayName = LOCTEXT("IntegratedLoudnessDisplayName", "Integrated"),
				.Value = TAttribute<TOptional<float>>::CreateLambda([this]() { return (LatestLoudnessResults.IsSet()) ? TOptional<float>(LatestLoudnessResults->IntegratedLoudness) : NullOpt; })
			});

		LoudnessMeterWidgetView.AddMeterValue(
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLKFSResults, ShortTermLoudness),
				.DisplayName = LOCTEXT("ShortTermLoudnessDisplayName", "Short Term"),
				.Value = TAttribute<TOptional<float>>::CreateLambda([this]() { return (LatestLoudnessResults.IsSet()) ? TOptional<float>(LatestLoudnessResults->ShortTermLoudness) : NullOpt; })
			});
		LoudnessMeterWidgetView.AddMeterValue(
			{
				.Name = GET_MEMBER_NAME_CHECKED(FLKFSResults, Loudness),
				.DisplayName = LOCTEXT("MomentaryLoudnessDisplayName", "Momentary"),
				.Value = TAttribute<TOptional<float>>::CreateLambda([this]() { return (LatestLoudnessResults.IsSet()) ? TOptional<float>(LatestLoudnessResults->Loudness) : NullOpt; })
			});

		Init(Params.NumChannels, Params.AudioDeviceId, Params.ExternalAudioBus);
	}

	FAudioLoudnessMeter::~FAudioLoudnessMeter()
	{
		Teardown();
	}

	void FAudioLoudnessMeter::SetAudioBusInfo(const FAudioBusInfo& AudioBusInfo)
	{
		Init(AudioBusInfo.AudioBus->GetNumChannels(), AudioBusInfo.AudioDeviceId, AudioBusInfo.AudioBus);
	}

	TSharedRef<SDockTab> FAudioLoudnessMeter::SpawnTab(const FSpawnTabArgs& Args) const
	{
		return SNew(SDockTab)
			.Clipping(EWidgetClipping::ClipToBounds)
			.Label(RackUnitTypeInfo.DisplayName)
			[
				LoudnessMeterWidgetView.MakeWidget()
			];
	}

	TSharedRef<IAudioAnalyzerRackUnit> FAudioLoudnessMeter::MakeRackUnit(const FAudioAnalyzerRackUnitConstructParams& Params)
	{
		const FAudioLoudnessMeterParams AnalyzerParams
		{
			.NumChannels = Params.AudioBusInfo.GetNumChannels(),
			.AudioDeviceId = Params.AudioBusInfo.AudioDeviceId,
			.ExternalAudioBus = Params.AudioBusInfo.AudioBus,
		};

		return MakeShared<FAudioLoudnessMeter>(AnalyzerParams);
	}

	void FAudioLoudnessMeter::Init(const int32 InNumChannels, const Audio::FDeviceId InAudioDeviceId, const TObjectPtr<UAudioBus> InExternalAudioBus)
	{
		Teardown();

		LKFSSettings = TStrongObjectPtr(NewObject<ULKFSSettings>());

		// Only create analyzers etc if we have an audio device:
		if (InAudioDeviceId != FAudioBusInfo::InvalidAudioDeviceId)
		{
			check(InNumChannels > 0);

			bUseExternalAudioBus = (InExternalAudioBus != nullptr);
			AudioBus = (bUseExternalAudioBus) ? TStrongObjectPtr(InExternalAudioBus.Get()) : TStrongObjectPtr(NewObject<UAudioBus>());
			AudioBus->AudioBusChannels = EAudioBusChannels(InNumChannels - 1);

			CreateLKFSAnalyzer();

			LKFSAnalyzer->StartAnalyzing(InAudioDeviceId, AudioBus.Get());
		}
	}

	void FAudioLoudnessMeter::Teardown()
	{
		if (LKFSAnalyzer.IsValid() && LKFSAnalyzer->IsValidLowLevel())
		{
			LKFSAnalyzer->StopAnalyzing();
			ReleaseLKFSAnalyzer();
		}

		AudioBus.Reset();
		LKFSSettings.Reset();
		bUseExternalAudioBus = false;
	}

	void FAudioLoudnessMeter::CreateLKFSAnalyzer()
	{
		ensure(!LKFSAnalyzer.IsValid());
		ensure(!LatestOverallLKFSResultsDelegateHandle.IsValid());

		LKFSAnalyzer = TStrongObjectPtr(NewObject<ULKFSAnalyzer>());
		LKFSAnalyzer->Settings = LKFSSettings.Get();
		LatestOverallLKFSResultsDelegateHandle = LKFSAnalyzer->OnLatestOverallLKFSResultsNative.AddRaw(this, &FAudioLoudnessMeter::OnLoudnessOutput);
	}

	void FAudioLoudnessMeter::ReleaseLKFSAnalyzer()
	{
		if (ensure(LKFSAnalyzer.IsValid() && LatestOverallLKFSResultsDelegateHandle.IsValid()))
		{
			LKFSAnalyzer->OnLatestOverallLKFSResultsNative.Remove(LatestOverallLKFSResultsDelegateHandle);
		}

		LatestOverallLKFSResultsDelegateHandle.Reset();
		LKFSAnalyzer.Reset();
	}

	void FAudioLoudnessMeter::OnLoudnessOutput(ULKFSAnalyzer* InLKFSAnalyzer, const FLKFSResults& InLoudnessResults)
	{
		if (InLKFSAnalyzer == LKFSAnalyzer.Get())
		{
			LatestLoudnessResults = InLoudnessResults;
		}
	}
} // namespace AudioWidgets

#undef LOCTEXT_NAMESPACE
