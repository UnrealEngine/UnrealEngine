// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Audio.h"
#include "Memory/SharedBuffer.h"
#include "Sound/SoundWave.h"
#include "Templates/Function.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FSoundWaveBakedAnalysisSpec,
	TEXT("Audio.Engine.SoundWaveBakedAnalysis"),
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)

	static constexpr int32 SampleRate = 48000;
	static constexpr float ToneAmplitude = 0.5f;

	TArray<TStrongObjectPtr<USoundWave>> Waves;

	static float Sine(int32 Frame, double Frequency)
	{
		return ToneAmplitude * static_cast<float>(FMath::Sin(UE_DOUBLE_TWO_PI * Frequency * Frame / SampleRate));
	}

	// A mono wave whose imported audio is Sample's frames, as an import leaves it, for the bake to read.
	USoundWave* MakeWave(int32 NumFrames, TFunctionRef<float(int32)> Sample)
	{
		TArray<int16> Pcm;
		Pcm.SetNumUninitialized(NumFrames);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Pcm[Frame] = static_cast<int16>(FMath::Clamp(FMath::RoundToInt32(Sample(Frame) * 32767.f), -32768, 32767));
		}
		TArray<uint8> WaveFile;
		SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16), 1, SampleRate);

		USoundWave* Wave = NewObject<USoundWave>(GetTransientPackage());
		Wave->NumChannels = 1;
		Wave->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
		Waves.Emplace(Wave);
		return Wave;
	}

	USoundWave* MakeToneSwitch(int32 SwitchFrame)
	{
		return MakeWave(SampleRate, [SwitchFrame](int32 Frame)
		{
			return Sine(Frame, Frame < SwitchFrame ? 1000.0 : 4000.0);
		});
	}

	// Turns one of the wave's analysis settings on through the edit path, which is what bakes.
	static void EnableThroughEditPath(USoundWave& Wave, FName PropertyName)
	{
		FProperty* Property = FindFProperty<FProperty>(USoundWave::StaticClass(), PropertyName);
		Wave.PreEditChange(Property);
		FBoolProperty* BoolProperty = CastFieldChecked<FBoolProperty>(Property);
		BoolProperty->SetPropertyValue_InContainer(&Wave, true);
		FPropertyChangedEvent Event(Property);
		Wave.PostEditChangeProperty(Event);
	}

	// Bakes the spectrum as turning on bEnableBakedFFTAnalysis in the editor does.
	static TArray<FSoundWaveSpectralTimeData> BakeSpectrum(USoundWave& Wave, const TArray<float>& Frequencies)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Wave.FrequenciesToAnalyze = Frequencies;
		EnableThroughEditPath(Wave, GET_MEMBER_NAME_CHECKED(USoundWave, bEnableBakedFFTAnalysis));
		TArray<FSoundWaveSpectralTimeData> Spectrum = Wave.CookedSpectralTimeData;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return Spectrum;
	}

END_DEFINE_SPEC(FSoundWaveBakedAnalysisSpec)

void FSoundWaveBakedAnalysisSpec::Define()
{
	AfterEach([this]()
	{
		Waves.Empty();
	});

	Describe(TEXT("Baked FFT analysis"), [this]()
	{
		It(TEXT("reads a baked spectrum whose frequencies changed without a re-bake"), [this]()
		{
			USoundWave* Wave = MakeToneSwitch(SampleRate / 2);
			const TArray<FSoundWaveSpectralTimeData> Spectrum = BakeSpectrum(*Wave, { 1000.f, 4000.f });
			if (!TestTrue(TEXT("Has a spectrum"), Spectrum.Num() > 1) || !TestEqual(TEXT("Baked bands"), Spectrum[0].Data.Num(), 2))
			{
				return;
			}

			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// A direct write skips the edit path, so nothing re-bakes.
			Wave->FrequenciesToAnalyze.Add(8000.f);
			struct FQuery
			{
				const TCHAR* What;
				float Time;
			};
			const FQuery Queries[] =
			{
				{ TEXT("Between frames"), 0.5f * (Spectrum[0].TimeSec + Spectrum[1].TimeSec) },
				{ TEXT("Past the last frame"), Spectrum.Last().TimeSec + 0.01f },
			};
			for (const FQuery& Query : Queries)
			{
				TArray<FSoundWaveSpectralData> Bands;
				uint32 LastIndex = 0;
				if (TestTrue(Query.What, Wave->GetInterpolatedCookedFFTDataForTime(Query.Time, LastIndex, Bands, false))
					&& TestEqual(Query.What, Bands.Num(), 2))
				{
					// The baked bands keep the frequencies they were baked with.
					TestEqual(Query.What, Bands[0].FrequencyHz, 1000.f);
					TestEqual(Query.What, Bands[1].FrequencyHz, 4000.f);
				}
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
