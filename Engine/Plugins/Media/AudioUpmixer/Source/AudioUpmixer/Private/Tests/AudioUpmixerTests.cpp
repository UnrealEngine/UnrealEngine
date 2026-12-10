// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioUpmixer.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AudioUpmixerTests
{
	constexpr uint32 SampleRate = 48000;

	/** Minimal sample for feeding the upmixer. */
	class FTestSample final : public IMediaAudioSample
	{
	public:
		FTestSample(TArray<float>&& InData, uint32 InChannels, EMediaAudioSampleFormat InFormat, uint32 InRate, const FTimespan& InTime)
			: Data(MoveTemp(InData)), Channels(InChannels), Format(InFormat), Rate(InRate), Time(InTime)
		{
		}

		virtual const void* GetBuffer() override { return Data.GetData(); }
		virtual uint32 GetChannels() const override { return Channels; }
		virtual FTimespan GetDuration() const override { return FTimespan::FromSeconds(double(GetFrames()) / Rate); }
		virtual EMediaAudioSampleFormat GetFormat() const override { return Format; }
		virtual uint32 GetFrames() const override { return Data.Num() / Channels; }
		virtual uint32 GetSampleRate() const override { return Rate; }
		virtual FMediaTimeStamp GetTime() const override { return FMediaTimeStamp(Time); }
		virtual TOptional<FTimecode> GetTimecode() const override { return FTimecode(Time.GetTotalSeconds(), FFrameRate(30, 1), false); }

	private:
		TArray<float> Data;
		uint32 Channels;
		EMediaAudioSampleFormat Format;
		uint32 Rate;
		FTimespan Time;
	};

	using FSamplePtr = TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe>;

	TSharedRef<IMediaAudioSample, ESPMode::ThreadSafe> MakeStereo(int32 NumFrames, TFunctionRef<void(int32, float&, float&)> Generator,
		int32 FirstFrame = 0, uint32 Rate = SampleRate)
	{
		TArray<float> Data;
		Data.SetNumUninitialized(NumFrames * 2);
		for (int32 i = 0; i < NumFrames; ++i)
		{
			Generator(FirstFrame + i, Data[2 * i], Data[2 * i + 1]);
		}
		const FTimespan Time = FTimespan::FromSeconds(double(FirstFrame) / SampleRate);
		return MakeShared<FTestSample, ESPMode::ThreadSafe>(MoveTemp(Data), 2, EMediaAudioSampleFormat::Float, Rate, Time);
	}

	struct FRunResult
	{
		TArray<FSamplePtr> Outputs;
		int32 NumInputFrames = 0;
		bool bAllAccepted = true;
	};

	/** Feeds a signal in packets of the given (repeating) sizes and collects all output, draining with Flush(). */
	FRunResult Run(FAudioUpmixer& Upmixer, int32 TotalFrames, TArrayView<const int32> PacketSizes,
		TFunctionRef<void(int32, float&, float&)> Generator, bool bDrainOutputsWhileRunning = true, bool bFadeOut = false)
	{
		FRunResult Result;
		int32 Frame = 0;
		int32 PacketIndex = 0;
		while (Frame < TotalFrames)
		{
			const int32 Size = FMath::Min(PacketSizes[PacketIndex++ % PacketSizes.Num()], TotalFrames - Frame);
			Result.bAllAccepted &= Upmixer.ProcessInput(MakeStereo(Size, Generator, Frame));
			Frame += Size;
			while (bDrainOutputsWhileRunning && Upmixer.IsOutputAvailable())
			{
				Result.Outputs.Add(Upmixer.GetOutput());
			}
		}
		Result.NumInputFrames = Frame;
		while (FSamplePtr Output = Upmixer.Flush(bFadeOut))
		{
			Result.Outputs.Add(Output);
		}
		return Result;
	}

	/** Returns the energy of each channel over the given frame range of the concatenated output. */
	TArray<double> ChannelEnergies(const FRunResult& Result, int32 FirstFrame, int32 EndFrame)
	{
		TArray<double> Energy;
		int32 Frame = 0;
		for (const FSamplePtr& Output : Result.Outputs)
		{
			const int32 Channels = Output->GetChannels();
			Energy.SetNumZeroed(Channels);
			const float* Data = static_cast<const float*>(Output->GetBuffer());
			for (uint32 i = 0; i < Output->GetFrames(); ++i, ++Frame)
			{
				if (Frame >= FirstFrame && Frame < EndFrame)
				{
					for (int32 Channel = 0; Channel < Channels; ++Channel)
					{
						Energy[Channel] += double(Data[i * Channels + Channel]) * Data[i * Channels + Channel];
					}
				}
			}
		}
		return Energy;
	}

	double Sum(const TArray<double>& Values)
	{
		double Total = 0.0;
		for (double Value : Values)
		{
			Total += Value;
		}
		return Total;
	}

	constexpr int32 TestFrames = 48000;
	constexpr int32 MeasureFrom = 8192;
	constexpr int32 MeasureTo = 40000;
	const int32 FixedPackets[] = { 1024 };

	float Tone(int32 Frame, float Hz, float Amplitude = 0.5f)
	{
		return Amplitude * FMath::Sin(UE_TWO_PI * Hz * Frame / SampleRate);
	}
}

using namespace AudioUpmixerTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioUpmixerPacketsTest, "Media.AudioUpmixer.PacketsAndMetadata",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FAudioUpmixerPacketsTest::RunTest(const FString&)
{
	for (EAudioUpmixLayout Layout : { EAudioUpmixLayout::Surround_5_1, EAudioUpmixLayout::Surround_7_1 })
	{
		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Config;
		Config.Layout = Layout;
		TestTrue("Configure", Upmixer.Configure(Config));

		// Variable packet sizes, including tiny ones.
		const int32 Sizes[] = { 480, 512, 1, 1000, 4097, 333, 2048, 77, 6000 };
		TArray<FSamplePtr> Inputs;
		TArray<FSamplePtr> Outputs;
		int32 Frame = 0;
		for (int32 Size : Sizes)
		{
			auto Input = MakeStereo(Size, [](int32 i, float& L, float& R) { L = Tone(i, 440.0f); R = Tone(i, 660.0f); }, Frame);
			Inputs.Add(Input);
			TestTrue("Accepted", Upmixer.ProcessInput(Input));
			Frame += Size;
			while (Upmixer.IsOutputAvailable())
			{
				Outputs.Add(Upmixer.GetOutput());
			}
		}
		TestFalse("No output available when empty", Upmixer.IsOutputAvailable());
		TestTrue("Configure is refused with pending data", !Upmixer.Configure(Config));

		while (FSamplePtr Output = Upmixer.Flush(false))
		{
			Outputs.Add(Output);
			TestFalse("Input is rejected while draining",
				Upmixer.ProcessInput(MakeStereo(10, [](int32, float& L, float& R) { L = R = 0.0f; })));
		}

		if (!TestEqual("Number of packets", Outputs.Num(), Inputs.Num()))
		{
			return false;
		}
		for (int32 i = 0; i < Inputs.Num(); ++i)
		{
			TestEqual("Frames", Outputs[i]->GetFrames(), Inputs[i]->GetFrames());
			TestEqual("Channels", Outputs[i]->GetChannels(), Layout == EAudioUpmixLayout::Surround_7_1 ? 8u : 6u);
			TestTrue("Format", Outputs[i]->GetFormat() == EMediaAudioSampleFormat::Float);
			TestEqual("Sample rate", Outputs[i]->GetSampleRate(), Inputs[i]->GetSampleRate());
			TestTrue("Time", Outputs[i]->GetTime() == Inputs[i]->GetTime());
			TestTrue("Duration", Outputs[i]->GetDuration() == Inputs[i]->GetDuration());
			TestTrue("Timecode", Outputs[i]->GetTimecode() == Inputs[i]->GetTimecode());
		}

		TestFalse("Nothing left after draining", Upmixer.IsOutputAvailable());
		TestTrue("Ready for a new stream", Upmixer.Configure(Config));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioUpmixerFadeOutTest, "Media.AudioUpmixer.FadeOut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FAudioUpmixerFadeOutTest::RunTest(const FString&)
{
	auto Generator = [](int32 i, float& L, float& R) { L = Tone(i, 440.0f); R = Tone(i, 660.0f); };
	const int32 Sizes[] = { 480, 1000, 777 };

	// Without fetching output while running, everything is pending when Flush starts, so the ramp spans the whole stream.
	FAudioUpmixer Plain;
	FAudioUpmixer Faded;
	if (!TestTrue("Configure", Plain.Configure(FAudioUpmixConfig()) && Faded.Configure(FAudioUpmixConfig())))
	{
		return false;
	}
	const FRunResult PlainResult = Run(Plain, TestFrames, Sizes, Generator, false, false);
	const FRunResult FadedResult = Run(Faded, TestFrames, Sizes, Generator, false, true);
	if (!TestEqual("Number of packets", FadedResult.Outputs.Num(), PlainResult.Outputs.Num()))
	{
		return false;
	}

	int32 Frame = 0;
	double MaxError = 0.0;
	float LastFrameMagnitude = 0.0f;
	for (int32 Packet = 0; Packet < PlainResult.Outputs.Num(); ++Packet)
	{
		const int32 Channels = PlainResult.Outputs[Packet]->GetChannels();
		const float* PlainData = static_cast<const float*>(PlainResult.Outputs[Packet]->GetBuffer());
		const float* FadedData = static_cast<const float*>(FadedResult.Outputs[Packet]->GetBuffer());
		for (uint32 i = 0; i < PlainResult.Outputs[Packet]->GetFrames(); ++i, ++Frame)
		{
			const double Gain = 1.0 - double(Frame) / (TestFrames - 1);
			for (int32 Channel = 0; Channel < Channels; ++Channel)
			{
				MaxError = FMath::Max(MaxError, FMath::Abs(double(FadedData[i * Channels + Channel]) - Gain * PlainData[i * Channels + Channel]));
				if (Frame == TestFrames - 1)
				{
					LastFrameMagnitude = FMath::Max(LastFrameMagnitude, FMath::Abs(FadedData[i * Channels + Channel]));
				}
			}
		}
	}
	TestEqual("All frames returned", Frame, TestFrames);
	TestTrue("Output follows a linear ramp", MaxError < 1.0e-5);
	TestEqual("Last frame is zero", LastFrameMagnitude, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioUpmixerRejectTest,"Media.AudioUpmixer.RejectAndReset",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FAudioUpmixerRejectTest::RunTest(const FString&)
{
	FAudioUpmixer Upmixer;
	auto Silence = [](int32, float& L, float& R) { L = R = 0.0f; };

	TestFalse("Rejects input before Configure", Upmixer.ProcessInput(MakeStereo(100, Silence)));
	TestFalse("No output before Configure", Upmixer.IsOutputAvailable());
	TestTrue("Flush has nothing before Configure", Upmixer.Flush(false) == nullptr);
	Upmixer.Reset();
	TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));

	TestTrue("Accepts stereo float", Upmixer.ProcessInput(MakeStereo(100, Silence)));
	TestFalse("Rejects sample rate change", Upmixer.ProcessInput(MakeStereo(100, Silence, 0, 44100)));
	TestFalse("Rejects zero sample rate", Upmixer.ProcessInput(MakeStereo(100, Silence, 0, 0)));
	TestFalse("Rejects empty sample", Upmixer.ProcessInput(MakeStereo(0, Silence)));
	TestFalse("Rejects too many frames", Upmixer.ProcessInput(MakeStereo((1 << 16) + 1, Silence)));
	TestTrue("Accepts the largest packet", Upmixer.ProcessInput(MakeStereo(1 << 16, Silence)));

	TArray<float> Mono;
	Mono.SetNumZeroed(100);
	TestFalse("Rejects mono", Upmixer.ProcessInput(MakeShared<FTestSample, ESPMode::ThreadSafe>(
		MoveTemp(Mono), 1, EMediaAudioSampleFormat::Float, SampleRate, FTimespan::Zero())));
	TArray<float> Int16Data;
	Int16Data.SetNumZeroed(100);
	TestFalse("Rejects non-float", Upmixer.ProcessInput(MakeShared<FTestSample, ESPMode::ThreadSafe>(
		MoveTemp(Int16Data), 2, EMediaAudioSampleFormat::Int16, SampleRate, FTimespan::Zero())));

	Upmixer.Reset();
	TestFalse("Reset discards pending output", Upmixer.IsOutputAvailable());
	TestTrue("Flush has nothing after reset", Upmixer.Flush(false) == nullptr);
	TestTrue("Accepts a new sample rate after reset", Upmixer.ProcessInput(MakeStereo(100, Silence, 0, 44100)));
	TestTrue("Flush returns the packet", Upmixer.Flush(false) != nullptr);
	TestTrue("Flush ends", Upmixer.Flush(false) == nullptr);

	FAudioUpmixConfig Invalid;
	Invalid.LfeUpperEndHz = Invalid.LfeLowEndHz;
	TestFalse("Rejects invalid configuration", Upmixer.Configure(Invalid));

	FAudioUpmixConfig InvalidLayout;
	InvalidLayout.Layout = static_cast<EAudioUpmixLayout>(7);
	TestFalse("Rejects an invalid layout", Upmixer.Configure(InvalidLayout));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioUpmixerSteeringTest, "Media.AudioUpmixer.Steering",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FAudioUpmixerSteeringTest::RunTest(const FString&)
{
	enum { FL, FR, C, LFE, SL, SR, BL, BR };

	// Center: identical left and right.
	{
		FAudioUpmixer Upmixer;
		TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = R = Tone(i, 1000.0f); });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		TestTrue("Mono goes to the center", Energy[C] > 0.99 * Sum(Energy));
	}

	// Hard left.
	{
		FAudioUpmixer Upmixer;
		TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = 0.0f; });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		TestTrue("Hard left goes to front left", Energy[FL] > 0.99 * Sum(Energy));
	}

	// Anti-phase: surround only. 5.1 and 7.1.
	{
		FAudioUpmixer Upmixer;
		TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = -L; });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		TestTrue("Anti-phase goes to the sides in 5.1", Energy[SL] + Energy[SR] > 0.99 * Sum(Energy));
	}
	{
		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Config;
		Config.Layout = EAudioUpmixLayout::Surround_7_1;
		Upmixer.Configure(Config);
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = -L; });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		TestTrue("Anti-phase goes to the backs in 7.1", Energy[BL] + Energy[BR] > 0.99 * Sum(Energy));
	}

	// LFE.
	for (const float Hz : { 25.0f, 5000.0f })
	{
		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Config;
		Config.bUseLfe = true;
		Config.LfeGainDb = 0.0f;
		Upmixer.Configure(Config);
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [Hz](int32 i, float& L, float& R) { L = R = Tone(i, Hz); });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		if (Hz < 100.0f)
		{
			TestTrue("Bass goes to the LFE", Energy[LFE] > 0.95 * Sum(Energy));
		}
		else
		{
			TestTrue("Treble stays out of the LFE", Energy[LFE] < 0.001 * Sum(Energy));
		}
	}

	// Out of phase bass cancels in the LFE channel, so it has to stay in the main channels.
	{
		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Config;
		Config.bUseLfe = true;
		Config.OutputGainDb = 0.0f;
		Config.SurroundGainDb = 0.0f;
		Upmixer.Configure(Config);
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = Tone(i, 25.0f); R = -L; });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		// The input has an energy of 0.25 per frame (two channels with an amplitude of 0.5).
		TestTrue("Out of phase bass stays in the sides", Energy[SL] + Energy[SR] > 0.9 * Sum(Energy));
		TestTrue("Out of phase bass keeps its level", Sum(Energy) > 0.5 * 0.25 * (MeasureTo - MeasureFrom));
	}

	// Bass that is only in one channel moves to the LFE channel at its full level.
	{
		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Config;
		Config.bUseLfe = true;
		Config.OutputGainDb = 0.0f;
		Config.SurroundGainDb = 0.0f;
		Config.LfeGainDb = 0.0f;
		Upmixer.Configure(Config);
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = Tone(i, 25.0f); R = 0.0f; });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		// The input has an energy of 0.125 per frame (one channel with an amplitude of 0.5).
		const double LevelDb = 10.0 * FMath::LogX(10.0, Sum(Energy) / (0.125 * (MeasureTo - MeasureFrom)));
		TestTrue("Panned bass goes to the LFE", Energy[LFE] > 0.95 * Sum(Energy));
		AddInfo(FString::Printf(TEXT("Panned bass level: %.2f dB"), LevelDb));
		TestTrue(FString::Printf(TEXT("Panned bass keeps its level (%.2f dB)"), LevelDb), FMath::Abs(LevelDb) < 0.5);
	}

	// When a signal switches from hard left to hard right, the decaying residual in front left follows the phase of the
	// signal. It is a filtered copy of it (each bin keeps its own residual gain), so it correlates with the signal
	// (about 0.56). With a phase that is unrelated to the signal there is no correlation (about 0).
	{
		constexpr int32 SwitchFrame = 24576;
		TArray<float> Noise;
		FRandomStream Random(42);
		for (int32 i = 0; i < TestFrames; ++i)
		{
			Noise.Add(Random.FRandRange(-0.5f, 0.5f));
		}
		FAudioUpmixer Upmixer;
		TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [&Noise](int32 i, float& L, float& R)
		{
			L = i < SwitchFrame ? Noise[i] : 0.0f;
			R = i < SwitchFrame ? 0.0f : Noise[i];
		});

		// From here on, only STFT frames that start after the switch contribute to the output.
		constexpr int32 From = SwitchFrame + 4096;
		constexpr int32 To = From + 2048;
		double Cross = 0.0;
		double PowerFL = 0.0;
		double PowerIn = 0.0;
		int32 Frame = 0;
		for (const FSamplePtr& Output : Result.Outputs)
		{
			const int32 Channels = Output->GetChannels();
			const float* Data = static_cast<const float*>(Output->GetBuffer());
			for (uint32 i = 0; i < Output->GetFrames(); ++i, ++Frame)
			{
				if (Frame >= From && Frame < To)
				{
					const double ValueFL = Data[i * Channels + FL];
					Cross += ValueFL * Noise[Frame];
					PowerFL += ValueFL * ValueFL;
					PowerIn += double(Noise[Frame]) * Noise[Frame];
				}
			}
		}
		const double Correlation = PowerFL > 0.0 ? Cross / FMath::Sqrt(PowerFL * PowerIn) : 0.0;
		AddInfo(FString::Printf(TEXT("Residual correlation with the signal: %.3f"), Correlation));
		TestTrue(FString::Printf(TEXT("Residual follows the signal (correlation %.3f)"), Correlation), Correlation > 0.3);
	}

	// The LFE gain attenuates only the LFE channel.
	{
		auto Measure = [](float LfeGainDb)
		{
			FAudioUpmixer Upmixer;
			FAudioUpmixConfig Config;
			Config.bUseLfe = true;
			Config.LfeGainDb = LfeGainDb;
			Upmixer.Configure(Config);
			// Bass for the LFE channel plus a tone that stays in the main channels.
			FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = R = Tone(i, 25.0f) + Tone(i, 1000.0f); });
			return ChannelEnergies(Result, MeasureFrom, MeasureTo);
		};
		const TArray<double> Unity = Measure(0.0f);
		const TArray<double> Default = Measure(FAudioUpmixConfig().LfeGainDb);
		const double LfeDb = 10.0 * FMath::LogX(10.0, Default[LFE] / Unity[LFE]);
		const double MainDb = 10.0 * FMath::LogX(10.0, (Sum(Default) - Default[LFE]) / (Sum(Unity) - Unity[LFE]));
		TestTrue(FString::Printf(TEXT("LFE gain applies to the LFE channel (%.2f dB)"), LfeDb), FMath::Abs(LfeDb + 10.0) < 0.1);
		TestTrue(FString::Printf(TEXT("LFE gain leaves the main channels alone (%.2f dB)"), MainDb), FMath::Abs(MainDb) < 0.01);

		FAudioUpmixer Upmixer;
		FAudioUpmixConfig Invalid;
		Invalid.LfeGainDb = -TNumericLimits<float>::Max();
		TestFalse("Rejects an invalid LFE gain", Upmixer.Configure(Invalid));
	}

	// Without LFE the channel is silent.
	{
		FAudioUpmixer Upmixer;
		TestTrue("Configure", Upmixer.Configure(FAudioUpmixConfig()));
		FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [](int32 i, float& L, float& R) { L = R = Tone(i, 50.0f); });
		const TArray<double> Energy = ChannelEnergies(Result, MeasureFrom, MeasureTo);
		TestTrue("LFE is silent when unused", Energy[LFE] == 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioUpmixerLevelTest, "Media.AudioUpmixer.Level",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FAudioUpmixerLevelTest::RunTest(const FString&)
{
	// Uncorrelated noise in left and right, as in wide stereo content.
	TArray<float> NoiseL;
	TArray<float> NoiseR;
	FRandomStream Random(1234);
	for (int32 i = 0; i < TestFrames; ++i)
	{
		NoiseL.Add(Random.FRandRange(-0.5f, 0.5f));
		NoiseR.Add(Random.FRandRange(-0.5f, 0.5f));
	}

	struct FCase
	{
		const TCHAR* Name;
		TFunction<void(int32, float&, float&)> Generator;
	};
	const FCase Cases[] =
	{
		{ TEXT("Mono"), [](int32 i, float& L, float& R) { L = R = Tone(i, 1000.0f); } },
		{ TEXT("90 degrees"), [](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = Tone(i + SampleRate / 4000, 1000.0f); } },
		{ TEXT("Half level right"), [](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = 0.5f * Tone(i + SampleRate / 6000, 1000.0f); } },
		{ TEXT("Uncorrelated noise"), [&NoiseL, &NoiseR](int32 i, float& L, float& R) { L = NoiseL[i]; R = NoiseR[i]; } },
	};

	// Without surround attenuation the upmix preserves energy: the output carries the energy of the input within 1 dB.
	for (EAudioUpmixLayout Layout : { EAudioUpmixLayout::Surround_5_1, EAudioUpmixLayout::Surround_7_1 })
	{
		for (const FCase& Case : Cases)
		{
			FAudioUpmixer Upmixer;
			FAudioUpmixConfig Config;
			Config.Layout = Layout;
			Config.OutputGainDb = 0.0f;
			Config.SurroundGainDb = 0.0f;
			TestTrue("Configure", Upmixer.Configure(Config));
			FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [&Case](int32 i, float& L, float& R) { Case.Generator(i, L, R); });

			double InputEnergy = 0.0;
			for (int32 i = MeasureFrom; i < MeasureTo; ++i)
			{
				float L, R;
				Case.Generator(i, L, R);
				InputEnergy += double(L) * L + double(R) * R;
			}
			const double LevelDb = 10.0 * FMath::LogX(10.0, Sum(ChannelEnergies(Result, MeasureFrom, MeasureTo)) / InputEnergy);
			TestTrue(FString::Printf(TEXT("%s keeps its level in %s (%.2f dB)"), Case.Name,
				Layout == EAudioUpmixLayout::Surround_7_1 ? TEXT("7.1") : TEXT("5.1"), LevelDb), FMath::Abs(LevelDb) < 1.0);
		}
	}

	// The surround gain attenuates only the surround channels. Anti-phase content goes to the sides (5.1) or backs (7.1),
	// mono content to the center.
	for (EAudioUpmixLayout Layout : { EAudioUpmixLayout::Surround_5_1, EAudioUpmixLayout::Surround_7_1 })
	{
		auto Measure = [Layout](float SurroundGainDb, bool bAntiPhase)
		{
			FAudioUpmixer Upmixer;
			FAudioUpmixConfig Config;
			Config.Layout = Layout;
			Config.SurroundGainDb = SurroundGainDb;
			Upmixer.Configure(Config);
			FRunResult Result = Run(Upmixer, TestFrames, FixedPackets, [bAntiPhase](int32 i, float& L, float& R) { L = Tone(i, 1000.0f); R = bAntiPhase ? -L : L; });
			return Sum(ChannelEnergies(Result, MeasureFrom, MeasureTo));
		};
		const TCHAR* LayoutName = Layout == EAudioUpmixLayout::Surround_7_1 ? TEXT("7.1") : TEXT("5.1");
		const double SurroundDb = 10.0 * FMath::LogX(10.0, Measure(-6.0f, true) / Measure(0.0f, true));
		TestTrue(FString::Printf(TEXT("Surround gain applies to the surround channels in %s (%.2f dB)"), LayoutName, SurroundDb), FMath::Abs(SurroundDb + 6.0) < 0.1);
		const double CenterDb = 10.0 * FMath::LogX(10.0, Measure(-6.0f, false) / Measure(0.0f, false));
		TestTrue(FString::Printf(TEXT("Surround gain leaves the center alone in %s (%.2f dB)"), LayoutName, CenterDb), FMath::Abs(CenterDb) < 0.1);
	}

	FAudioUpmixer Upmixer;
	FAudioUpmixConfig Invalid;
	Invalid.SurroundGainDb = TNumericLimits<float>::Max();
	TestFalse("Rejects an invalid surround gain", Upmixer.Configure(Invalid));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
