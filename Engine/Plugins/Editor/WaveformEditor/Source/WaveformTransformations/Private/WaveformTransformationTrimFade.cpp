// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationTrimFade.h"
#include "Sound/SoundWave.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaveformTransformationTrimFade)

namespace
{
	// Makes the two functions for SCurve meet at (0.5, 0.5)
	const double XMultiplier = FMath::Sqrt(10.0) / 5.0;
}

const TMap<EWaveEditorFadeMode, TSubclassOf<UFadeFunction>> UWaveformTransformationTrimFade::FadeModeToFadeFunctionMap =
{
	{EWaveEditorFadeMode::Linear, UFadeFunctionLinear::StaticClass()},
	{EWaveEditorFadeMode::Exponential, UFadeCurveFunctionExponential::StaticClass()},
	{EWaveEditorFadeMode::Logarithmic, UFadeCurveFunctionLogarithmic::StaticClass()},
	{EWaveEditorFadeMode::Sigmoid, UFadeCurveFunctionSigmoid::StaticClass()}
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const TMap<EWaveEditorFadeMode, float> UWaveformTransformationTrimFade::FadeModeToCurveValueMap =
{
	{EWaveEditorFadeMode::Linear, 1.0f},
	{EWaveEditorFadeMode::Exponential, 3.0f},
	{EWaveEditorFadeMode::Logarithmic, 0.25f},
	{EWaveEditorFadeMode::Sigmoid, UWaveformTransformationTrimFade::MinFadeCurve}
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

const float UWaveformTransformationTrimFade::MinFadeCurve = -0.1f;
const float UWaveformTransformationTrimFade::MaxFadeCurve = 10.f;

namespace WaveformTransformationTrimFadeNames
{
	static FLazyName StartTimeName(GET_MEMBER_NAME_CHECKED(UWaveformTransformationTrimFade, StartTime));
	static FLazyName EndTimeName(GET_MEMBER_NAME_CHECKED(UWaveformTransformationTrimFade, EndTime));
}

static void ApplyFadeIn(Audio::FAlignedFloatBuffer& InputAudio, const FFadeFunctionData& FadeFunctions, const float FadeLength, const float FadeCurve, const float SCurveSharpness, const int32 NumChannels, const float SampleRate)
{
	check(NumChannels > 0);
	check(SampleRate > 0.f);
	const float FadeDuration = FadeFunctions.FadeIn ? FadeFunctions.FadeIn->Duration : FadeLength;
	const int32 FadeNumFrames = FMath::Min(FadeDuration * SampleRate, InputAudio.Num() / NumChannels);

	if (InputAudio.Num() < NumChannels || FadeDuration < SMALL_NUMBER || FadeNumFrames == 0)
	{
		return;
	}

	float* InputPtr = InputAudio.GetData();

	for (int32 FrameIndex = 0; FrameIndex < FadeNumFrames; ++FrameIndex)
	{
		const float FadeFraction = static_cast<float>(FrameIndex) / static_cast<float>(FadeNumFrames);
		check(FadeFraction <= 1.0f);
		check(FadeFraction >= 0.0f);

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const float EnvValue = FadeFunctions.FadeIn ? FadeFunctions.FadeIn->GetFadeInCurveValue(FadeFraction) :
		UWaveformTransformationTrimFade::GetFadeInCurveValue(FadeCurve, FadeFraction, SCurveSharpness);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		for (int32 ChannelIt = 0; ChannelIt < NumChannels; ++ChannelIt)
		{
			*(InputPtr + ChannelIt) *= EnvValue;
		}

		InputPtr += NumChannels;
	}
}

static void ApplyFadeOut(Audio::FAlignedFloatBuffer& InputAudio, const FFadeFunctionData& FadeFunctions, const float FadeLength, const float FadeCurve, const float SCurveSharpness, const int32 NumChannels, const float SampleRate)
{
	check(NumChannels > 0);
	check(SampleRate > 0.f);
	const float FadeDuration = FadeFunctions.FadeOut ? FadeFunctions.FadeOut->Duration : FadeLength;
	const int32 FadeNumFrames = FMath::Min(FadeDuration * SampleRate, InputAudio.Num() / NumChannels);

	if (InputAudio.Num() < NumChannels || FadeDuration < SMALL_NUMBER || FadeNumFrames == 0)
	{
		return;
	}

	const int32 StartSampleIndex = InputAudio.Num() - (FadeNumFrames * NumChannels);
	float* InputPtr = &InputAudio[StartSampleIndex];

	for (int32 FrameIndex = 0; FrameIndex < FadeNumFrames; ++FrameIndex)
	{
		const float FadeFraction = static_cast<float>(FrameIndex) / static_cast<float>(FadeNumFrames);
		check(FadeFraction <= 1.0f);
		check(FadeFraction >= 0.0f);

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const float EnvValue = FadeFunctions.FadeOut ? FadeFunctions.FadeOut->GetFadeOutCurveValue(FadeFraction) :
		UWaveformTransformationTrimFade::GetFadeOutCurveValue(FadeCurve, FadeFraction, SCurveSharpness);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		for (int32 ChannelIt = 0; ChannelIt < NumChannels; ++ChannelIt)
		{
			*(InputPtr + ChannelIt) *= EnvValue;
		}

		InputPtr += NumChannels;
	}
}
PRAGMA_DISABLE_DEPRECATION_WARNINGS
FWaveTransformationTrimFade::FWaveTransformationTrimFade(const FFadeFunctionData& InFadeFunctions, double InStartTime, double InEndTime, float InStartFadeTime, float InStartFadeCurve, float InStartSCurveSharpness, float InEndFadeTime, float InEndFadeCurve, float InEndSCurveSharpness)
	: FadeFunctions(InFadeFunctions)
	, StartTime(InStartTime)
	, EndTime(InEndTime)
	, StartFadeTime(InStartFadeTime)
	, StartFadeCurve(FMath::Max(InStartFadeCurve, UWaveformTransformationTrimFade::MinFadeCurve))
	, StartSCurveSharpness(InStartSCurveSharpness)
	, EndFadeTime(InEndFadeTime)
	, EndFadeCurve(FMath::Max(InEndFadeCurve, UWaveformTransformationTrimFade::MinFadeCurve))
	, EndSCurveSharpness(InEndSCurveSharpness){}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FWaveTransformationTrimFade::ProcessAudio(Audio::FWaveformTransformationWaveInfo& InOutWaveInfo) const
{
	check(InOutWaveInfo.SampleRate > 0.f && InOutWaveInfo.Audio != nullptr);

	Audio::FAlignedFloatBuffer& InputAudio = *InOutWaveInfo.Audio;

	if(InputAudio.Num() == 0)
	{
		return;
	}

	const int64 LastInputAudioIndex = InputAudio.Num() - 1;
	int64 StartSample = FMath::Min(FMath::FloorToInt64(StartTime * InOutWaveInfo.SampleRate) * InOutWaveInfo.NumChannels, LastInputAudioIndex - InOutWaveInfo.NumChannels);
	int64 EndSample = InputAudio.Num();
	
	if(EndTime > 0.f)
	{	
		const int64 EndFrame = FMath::RoundToInt64(EndTime * InOutWaveInfo.SampleRate);
		EndSample = EndFrame * InOutWaveInfo.NumChannels;
		EndSample = FMath::Min(EndSample, LastInputAudioIndex);
	}

	if (StartSample > EndSample - InOutWaveInfo.NumChannels)
	{
		StartSample = EndSample - InOutWaveInfo.NumChannels;
	}

	const int64 FinalSize = EndSample - StartSample;

	InOutWaveInfo.StartFrameOffset = StartSample - (StartSample % InOutWaveInfo.NumChannels);
	InOutWaveInfo.NumEditedSamples = FinalSize;
	
	if (FinalSize > InputAudio.Num() || FinalSize <= 0)
	{
		return;
	}

	const bool bProcessFades = StartFadeTime > 0.f || EndFadeTime > 0.f;

	if (!bProcessFades && FinalSize == InputAudio.Num())
	{
		return;
	}

	TArray<float> TempBuffer;
	TempBuffer.AddUninitialized(FinalSize);

	FMemory::Memcpy(TempBuffer.GetData(), &InputAudio[StartSample], FinalSize * sizeof(float));

	InputAudio.Empty();
	InputAudio.AddUninitialized(FinalSize);

	FMemory::Memcpy(InputAudio.GetData(), TempBuffer.GetData(), FinalSize * sizeof(float));

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if ((FadeFunctions.FadeIn && FadeFunctions.FadeIn->Duration > 0.f) || StartFadeTime > 0.f)
	{
		ApplyFadeIn(InputAudio, FadeFunctions, StartFadeTime, StartFadeCurve, StartSCurveSharpness, InOutWaveInfo.NumChannels, InOutWaveInfo.SampleRate);
	}

	if ((FadeFunctions.FadeOut && FadeFunctions.FadeOut->Duration > 0.f) || EndFadeTime > 0.f)
	{
		ApplyFadeOut(InputAudio, FadeFunctions, EndFadeTime, EndFadeCurve, EndSCurveSharpness, InOutWaveInfo.NumChannels, InOutWaveInfo.SampleRate);
	}	
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UWaveformTransformationTrimFade::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const float MaxDuration = EndTime - StartTime;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	EndFadeTime = FMath::Min(EndFadeTime, MaxDuration);
	StartFadeTime = FMath::Min(StartFadeTime, MaxDuration);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	if (FadeFunctions.FadeIn)
	{
		FadeFunctions.FadeIn->Duration = FMath::Min(FadeFunctions.FadeIn->Duration, MaxDuration);
	}

	if (FadeFunctions.FadeOut)
	{
		FadeFunctions.FadeOut->Duration = FMath::Min(FadeFunctions.FadeOut->Duration, MaxDuration);
	}
}

Audio::FTransformationPtr UWaveformTransformationTrimFade::CreateTransformation() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return MakeUnique<FWaveTransformationTrimFade>(FadeFunctions, StartTime, EndTime, StartFadeTime, StartFadeCurve, StartSCurveSharpness, EndFadeTime, EndFadeCurve, EndSCurveSharpness);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UWaveformTransformationTrimFade::UpdateConfiguration(FWaveTransformUObjectConfiguration& InOutConfiguration)
{
	UpdateDurationProperties(InOutConfiguration.EndTime - InOutConfiguration.StartTime);

	InOutConfiguration.StartTime = StartTime;
	InOutConfiguration.EndTime = EndTime;
}

const double UWaveformTransformationTrimFade::GetFadeInCurveValue(const float StartFadeCurve, const double FadeFraction, const float SCurveSharpness)
{
	double CurveValue = 1;

	if (StartFadeCurve < 0)
	{
		const double X = FadeFraction;
		const double A = static_cast<float>(-FMath::Clamp(SCurveSharpness, 0.1f, 1.0f));
		const double K = 20 * FMath::Pow(A, 5.0);

		if (FadeFraction <= 0.5)
		{
			CurveValue = -(FMath::Tanh(K * PI * FMath::LogX(10, XMultiplier * X) + ((K * PI) / 2))) / 2 + 0.5;
		}
		else
		{
			CurveValue = (FMath::Tanh(K * PI * FMath::LogX(10, XMultiplier * (-X + 1)) + ((K * PI) / 2))) / 2 + 0.5;
		}
	}
	else
	{
		CurveValue = FMath::Pow(FadeFraction, StartFadeCurve);
	}

	return CurveValue;
}

const double UWaveformTransformationTrimFade::GetFadeOutCurveValue(const float EndFadeCurve, const double FadeFraction, const float SCurveSharpness)
{
	double CurveValue = 1;
	
	if (EndFadeCurve < 0)
	{
		const double X = FadeFraction;
		const double A = static_cast<float>(FMath::Clamp(SCurveSharpness, 0.1f, 1.0f));
		const double K = 20 * FMath::Pow(A, 5.0);

		if (FadeFraction <= 0.5)
		{
			CurveValue = -(FMath::Tanh(K * PI * FMath::LogX(10, XMultiplier * X) + ((K * PI) / 2))) / 2 + 0.5;
		}
		else
		{
			CurveValue = (FMath::Tanh(K * PI * FMath::LogX(10, XMultiplier * (-X + 1)) + ((K * PI) / 2))) / 2 + 0.5;
		}
	}
	else
	{
		// Changed from 1.f - FMath::Pow(FadeFraction, FadeCurve) so that the fade out curve is a horizontally mirrored version of fade in 
		// instead of vertically mirrored
		CurveValue = FMath::Pow(-FadeFraction + 1, EndFadeCurve);
	}

	return CurveValue;
}

void UWaveformTransformationTrimFade::UpdateDurationProperties(const float InAvailableDuration)
{
	check(InAvailableDuration > 0)
	AvailableWaveformDuration = InAvailableDuration;
	StartTime = FMath::Clamp(StartTime, 0.f, AvailableWaveformDuration - UE_KINDA_SMALL_NUMBER);
	EndTime = EndTime < 0 ? EndTime = AvailableWaveformDuration : FMath::Clamp(EndTime, StartTime + UE_KINDA_SMALL_NUMBER, AvailableWaveformDuration);
}

const double UFadeFunctionLinear::GetFadeInCurveValue(const double FadeFraction) const
{
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return FadeFraction;
}

const double UFadeFunctionLinear::GetFadeOutCurveValue(const double FadeFraction) const
{
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return 1.0 - FadeFraction;
}

const double UFadeCurveFunctionExponential::GetFadeInCurveValue(const double FadeFraction) const
{
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return FMath::Pow(FadeFraction, FadeCurve);
}

const double UFadeCurveFunctionExponential::GetFadeOutCurveValue(const double FadeFraction) const
{
	// Pow functions return NaN for negative bases with non-integer exponents
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return FMath::Pow(-FadeFraction + 1.0, FadeCurve);
}

const double UFadeCurveFunctionLogarithmic::GetFadeInCurveValue(const double FadeFraction) const
{
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return FMath::Pow(FadeFraction, FadeCurve);
}

const double UFadeCurveFunctionLogarithmic::GetFadeOutCurveValue(const double FadeFraction) const
{
	// Pow functions return NaN for negative bases with non-integer exponents
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);

	return FMath::Pow(-FadeFraction + 1.0, FadeCurve);
}

const double UFadeCurveFunctionSigmoid::GetFadeInCurveValue(const double FadeFraction) const
{
	// LogX will produce NaN if FadeFraction is <= 0 or is 1
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);
	check(XMultiplier > 0.0);

	if (FadeFraction == 0.f || FadeFraction == 1.f)
	{
		return FadeFraction;
	}

	double CurveValue = 1;
	const double x = FadeFraction;
	const double a = static_cast<float>(-FMath::Clamp(SFadeCurve, 0.1f, 1.0f));
	const double k = 20 * FMath::Pow(a, 5);

	if (FadeFraction <= 0.5)
	{
		CurveValue = -(FMath::Tanh(k * PI * FMath::LogX(10, XMultiplier * x) + ((k * PI) / 2))) / 2 + 0.5;
	}
	else
	{
		CurveValue = (FMath::Tanh(k * PI * FMath::LogX(10, XMultiplier * (-x + 1)) + ((k * PI) / 2))) / 2 + 0.5;
	}

	return CurveValue;
}

const double UFadeCurveFunctionSigmoid::GetFadeOutCurveValue(const double FadeFraction) const
{
	// LogX will produce NaN if FadeFraction is <= 0 or is 1
	check(FadeFraction <= 1.f);
	check(FadeFraction >= 0.f);
	check(XMultiplier > 0.0);

	if (FadeFraction == 0.f || FadeFraction == 1.f)
	{
		return 1.0 - FadeFraction;
	}

	double CurveValue = 1;
	const double x = FadeFraction;
	const double a = static_cast<float>(FMath::Clamp(SFadeCurve, 0.1f, 1.0f));
	const double k = 20 * FMath::Pow(a, 5);

	if (FadeFraction <= 0.5)
	{
		CurveValue = -(FMath::Tanh(k * PI * FMath::LogX(10, XMultiplier * x) + ((k * PI) / 2))) / 2 + 0.5;
	}
	else
	{
		CurveValue = (FMath::Tanh(k * PI * FMath::LogX(10, XMultiplier * (-x + 1)) + ((k * PI) / 2))) / 2 + 0.5;
	}

	return CurveValue;
}
