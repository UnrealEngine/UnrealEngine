// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "Audio/AudioSpeakers.h"
#include "AudioEditorModule.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/ArrayView.h"
#include "Editor.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "ObjectTools.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/UnrealType.h"
#include "WaveformEditorSubsystem.h"
#include "WaveformTransformationMarkers.h"
#include "WaveformTransformationNormalize.h"
#include "WaveformTransformationTrimFade.h"

BEGIN_DEFINE_SPEC(
	FWaveformEditorSubsystemSpec,
	TEXT("Audio.WaveformEditor.Subsystem"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 SampleRate = 48000;
	static constexpr double TrimEndSeconds = 0.5;
	const FString PackagePath = TEXT("/Game/WaveformEditorSubsystemSpec");

	UWaveformEditorSubsystem* Subsystem = nullptr;
	USoundWave* Source = nullptr;
	TArray<TWeakObjectPtr<USoundWave>> Created;

	// One second of a 440 Hz sine at half scale.
	static TArray<int16> MakeSineSamples()
	{
		TArray<int16> Samples;
		Samples.SetNumUninitialized(SampleRate);
		for (int32 Index = 0; Index < SampleRate; ++Index)
		{
			Samples[Index] = static_cast<int16>(16384.f * FMath::Sin(UE_TWO_PI * 440.f * Index / SampleRate));
		}
		return Samples;
	}

	// Quad as the importer stores it: one mono WAV per slot (FL, FR, LS, RS). Only the ToneChannels have the sine.
	static USoundWave* MakeQuadWave(TConstArrayView<int32> ToneChannels)
	{
		static constexpr EAudioSpeakers QuadSpeakers[] = { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_LeftSurround, SPEAKER_RightSurround };
		constexpr int32 NumQuadChannels = UE_ARRAY_COUNT(QuadSpeakers);

		USoundWave* Wave = NewObject<USoundWave>();
		Wave->ChannelOffsets.SetNumZeroed(SPEAKER_Count);
		Wave->ChannelSizes.SetNumZeroed(SPEAKER_Count);

		const TArray<int16> Sine = MakeSineSamples();
		TArray<int16> Silence;
		Silence.SetNumZeroed(Sine.Num());

		TArray<uint8> StoredFiles;
		for (int32 Channel = 0; Channel < NumQuadChannels; ++Channel)
		{
			const TArray<int16>& Samples = ToneChannels.Contains(Channel) ? Sine : Silence;
			TArray<uint8> ChannelFile;
			SerializeWaveFile(ChannelFile, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(int16), 1, SampleRate);
			Wave->ChannelOffsets[QuadSpeakers[Channel]] = StoredFiles.Num();
			Wave->ChannelSizes[QuadSpeakers[Channel]] = ChannelFile.Num();
			StoredFiles.Append(ChannelFile);
		}

		Wave->RawData.UpdatePayload(FSharedBuffer::Clone(StoredFiles.GetData(), StoredFiles.Num()));
		Wave->SetImportedSampleRate(SampleRate);
		Wave->SetSampleRate(SampleRate);
		Wave->NumChannels = NumQuadChannels;
		Wave->TotalSamples = Sine.Num() * NumQuadChannels;
		Wave->Duration = 1.f;
		return Wave;
	}

	// One second of mono sine with a trim to the first half.
	void InitSource()
	{
		const TArray<int16> Samples = MakeSineSamples();

		TArray<uint8> WaveFile;
		SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(int16), 1, SampleRate);

		Source = NewObject<USoundWave>();
		Source->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
		Source->SetImportedSampleRate(SampleRate);
		Source->SetSampleRate(SampleRate);
		Source->NumChannels = 1;
		Source->TotalSamples = Samples.Num();
		Source->Duration = 1.f;

		UWaveformTransformationTrimFade* Trim = NewObject<UWaveformTransformationTrimFade>(Source);
		Trim->EndTime = TrimEndSeconds;
		Source->Transformations = { Trim };
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(USoundWave::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundWave, Transformations)));
		Source->PostEditChangeProperty(ChangedEvent);
	}

	FString NewAssetName() const
	{
		return FString::Printf(TEXT("SW_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	USoundWave* Export(USoundWave* SoundWave, const FString& AssetName, EWaveformExportChannelFormat ChannelFormat, FString& OutRaised)
	{
		USoundWave* Result = nullptr;
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([this, SoundWave, &AssetName, ChannelFormat, &Result]()
		{
			Result = Subsystem->ExportTransformedSoundWave(SoundWave, PackagePath, AssetName, ChannelFormat);
		});
		OutRaised = Capture.GetCapturedMessage();
		Created.Add(Result);
		return Result;
	}

	USoundWave* ExportExpectingSuccess(EWaveformExportChannelFormat ChannelFormat = EWaveformExportChannelFormat::Default)
	{
		FString Raised;
		USoundWave* Result = Export(Source, NewAssetName(), ChannelFormat, Raised);
		TestEqual(TEXT("Raised error"), Raised, FString());
		TestNotNull(TEXT("Exported wave"), Result);
		return Result;
	}

	void ExpectRaises(USoundWave* SoundWave, const FString& AssetName, const FString& ExpectedSubstring)
	{
		FString Raised;
		TestNull(TEXT("Exported wave"), Export(SoundWave, AssetName, EWaveformExportChannelFormat::Default, Raised));
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *ExpectedSubstring), Raised.Contains(ExpectedSubstring));
	}

	template <typename CallType>
	FString CaptureRaised(CallType&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(Forward<CallType>(Call));
		return Capture.GetCapturedMessage();
	}

	void ExpectRaisesContaining(const FString& Raised, const FString& ExpectedSubstring)
	{
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *ExpectedSubstring), Raised.Contains(ExpectedSubstring));
	}

END_DEFINE_SPEC(FWaveformEditorSubsystemSpec)

void FWaveformEditorSubsystemSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor->GetEditorSubsystem<UWaveformEditorSubsystem>();
		InitSource();
	});

	AfterEach([this]()
	{
		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<USoundWave>& Wave : Created)
		{
			if (Wave.IsValid())
			{
				ToDelete.Add(Wave.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();
	});

	Describe(TEXT("ExportTransformedSoundWave"), [this]()
	{
		It(TEXT("writes the trimmed audio to a new wave with no transformations"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess();
			if (!Exported)
			{
				return;
			}
			TestEqual(TEXT("Package"), Exported->GetPackage()->GetName(), PackagePath / Exported->GetName());
			TestEqual(TEXT("Channels"), static_cast<int32>(Exported->NumChannels), 1);
			TestTrue(FString::Printf(TEXT("Duration %f is the trimmed length"), Exported->Duration), FMath::IsNearlyEqual(Exported->Duration, static_cast<float>(TrimEndSeconds), 0.01f));
			TestEqual(TEXT("Exported transformations"), Exported->Transformations.Num(), 0);
			TestEqual(TEXT("Source transformations"), Source->Transformations.Num(), 1);
		});

		It(TEXT("copies the source's settings"), [this]()
		{
			Source->Volume = 0.5f;
			USoundWave* Exported = ExportExpectingSuccess();
			if (Exported)
			{
				TestEqual(TEXT("Volume"), Exported->Volume, 0.5f);
			}
		});

		It(TEXT("upmixes to stereo when asked"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess(EWaveformExportChannelFormat::Stereo);
			if (Exported)
			{
				TestEqual(TEXT("Channels"), static_cast<int32>(Exported->NumChannels), 2);
			}
		});

		It(TEXT("raises for a missing sound wave"), [this]()
		{
			ExpectRaises(nullptr, NewAssetName(), TEXT("must not be None"));
		});

		It(TEXT("raises when the asset already exists"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess();
			if (Exported)
			{
				ExpectRaises(Source, Exported->GetName(), TEXT("already exists"));
			}
		});

		It(TEXT("raises where the Waveform Editor is restricted"), [this]()
		{
			IAudioEditorModule& AudioEditorModule = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor");
			const bool bWasRestricted = AudioEditorModule.IsRestrictedMode();
			AudioEditorModule.SetRestrictedMode(true);
			ON_SCOPE_EXIT
			{
				AudioEditorModule.SetRestrictedMode(bWasRestricted);
			};
			ExpectRaises(Source, NewAssetName(), TEXT("isn't available"));
		});
	});

	Describe(TEXT("Markers"), [this]()
	{
		It(TEXT("adds markers with increasing IDs that reach the wave's cue points"), [this]()
		{
			const int32 First = Subsystem->AddMarker(Source, TEXT("Hit"), 1000);
			const int32 Second = Subsystem->AddMarker(Source, TEXT("Tail"), 2000);
			TestEqual(TEXT("Second ID"), Second, First + 1);

			const TArray<FSoundWaveCuePoint> Markers = Subsystem->GetMarkers(Source);
			TestEqual(TEXT("Marker count"), Markers.Num(), 2);

			const TArray<FSoundWaveCuePoint> CuePoints = Source->GetCuePointsScaledForSampleRate(SampleRate);
			const FSoundWaveCuePoint* Hit = CuePoints.FindByPredicate([First](const FSoundWaveCuePoint& CuePoint) { return CuePoint.CuePointID == First; });
			if (TestNotNull(TEXT("Hit in the wave's cue points"), Hit))
			{
				TestEqual(TEXT("Label"), Hit->Label, FString(TEXT("Hit")));
				TestEqual(TEXT("Frame"), Hit->FramePosition, static_cast<int64>(1000));
				TestFalse(TEXT("Is loop region"), Hit->IsLoopRegion());
			}
		});

		It(TEXT("adds loop regions"), [this]()
		{
			const int32 Id = Subsystem->AddLoopRegion(Source, TEXT("Loop"), 100, 4800);
			const TArray<FSoundWaveCuePoint> Markers = Subsystem->GetMarkers(Source);
			if (TestEqual(TEXT("Marker count"), Markers.Num(), 1))
			{
				TestEqual(TEXT("ID"), Markers[0].CuePointID, Id);
				TestTrue(TEXT("Is loop region"), Markers[0].IsLoopRegion());
				TestEqual(TEXT("Length"), Markers[0].FrameLength, static_cast<int64>(4800));
			}
		});

		It(TEXT("edits and removes markers by ID"), [this]()
		{
			const int32 Kept = Subsystem->AddMarker(Source, TEXT("Kept"), 10);
			const int32 Removed = Subsystem->AddMarker(Source, TEXT("Removed"), 20);
			TestTrue(TEXT("SetMarker"), Subsystem->SetMarker(Source, Kept, TEXT("Moved"), 30));
			TestTrue(TEXT("RemoveMarker"), Subsystem->RemoveMarker(Source, Removed));

			const TArray<FSoundWaveCuePoint> Markers = Subsystem->GetMarkers(Source);
			if (TestEqual(TEXT("Marker count"), Markers.Num(), 1))
			{
				TestEqual(TEXT("ID"), Markers[0].CuePointID, Kept);
				TestEqual(TEXT("Label"), Markers[0].Label, FString(TEXT("Moved")));
				TestEqual(TEXT("Frame"), Markers[0].FramePosition, static_cast<int64>(30));
			}
		});

		It(TEXT("keeps a loop region's length when none is given"), [this]()
		{
			const int32 Id = Subsystem->AddLoopRegion(Source, TEXT("Loop"), 100, 4800);
			TestTrue(TEXT("SetMarker"), Subsystem->SetMarker(Source, Id, TEXT("Moved"), 200));
			const TArray<FSoundWaveCuePoint> Markers = Subsystem->GetMarkers(Source);
			if (TestEqual(TEXT("Marker count"), Markers.Num(), 1))
			{
				TestEqual(TEXT("Frame"), Markers[0].FramePosition, static_cast<int64>(200));
				TestEqual(TEXT("Length"), Markers[0].FrameLength, static_cast<int64>(4800));
			}
		});

		It(TEXT("edits cue points imported with the wave"), [this]()
		{
			FSoundWaveCuePoint Imported;
			Imported.CuePointID = 5;
			Imported.Label = TEXT("Imported");
			Imported.FramePosition = 100;
			Source->SetSoundWaveCuePoints({ Imported });
			Source->SetCuePointOrigin(ESoundWaveCuePointOrigin::WaveFile);

			const TArray<FSoundWaveCuePoint> Before = Subsystem->GetMarkers(Source);
			if (TestEqual(TEXT("Markers before any edit"), Before.Num(), 1))
			{
				TestEqual(TEXT("Imported ID"), Before[0].CuePointID, 5);
			}

			TestEqual(TEXT("New ID follows the imported one"), Subsystem->AddMarker(Source, TEXT("New"), 200), 6);
			TestTrue(TEXT("RemoveMarker"), Subsystem->RemoveMarker(Source, 5));
			TestEqual(TEXT("Marker count"), Subsystem->GetMarkers(Source).Num(), 1);
		});

		It(TEXT("raises rather than crashing when unconfigured markers are replaced by the wave's cue points"), [this]()
		{
			UWaveformTransformationMarkers* Unconfigured = NewObject<UWaveformTransformationMarkers>(Source);
			FSoundWaveCuePoint Staged;
			Staged.CuePointID = 7;
			Unconfigured->Markers->CuesAndLoops.Add(Staged);
			Source->Transformations.Add(Unconfigured);

			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->SetMarker(Source, 7, TEXT("X"), 0); }), TEXT("no marker with ID 7"));
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->RemoveMarker(Source, 7); }), TEXT("no marker with ID 7"));
		});

		It(TEXT("raises instead of overflowing the marker ID"), [this]()
		{
			FSoundWaveCuePoint Imported;
			Imported.CuePointID = MAX_int32;
			Source->SetSoundWaveCuePoints({ Imported });
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddMarker(Source, TEXT("Next"), 0); }), TEXT("highest marker ID"));
		});

		It(TEXT("raises for unknown IDs"), [this]()
		{
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->RemoveMarker(Source, 42); }), TEXT("no marker with ID 42"));
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->SetMarker(Source, 42, TEXT("X"), 0); }), TEXT("no marker with ID 42"));
		});

		It(TEXT("raises for frames outside the wave"), [this]()
		{
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddMarker(Source, TEXT("Late"), SampleRate); }), TEXT("outside"));
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddLoopRegion(Source, TEXT("Short"), 0, 1); }), TEXT("loop region"));
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddLoopRegion(Source, TEXT("Long"), SampleRate - 100, 200); }), TEXT("loop region"));
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddLoopRegion(Source, TEXT("Huge"), 100, MAX_int64); }), TEXT("loop region"));
			TestEqual(TEXT("Marker count"), Subsystem->GetMarkers(Source).Num(), 0);
		});

		It(TEXT("raises where the Waveform Editor is restricted"), [this]()
		{
			IAudioEditorModule& AudioEditorModule = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor");
			const bool bWasRestricted = AudioEditorModule.IsRestrictedMode();
			AudioEditorModule.SetRestrictedMode(true);
			ON_SCOPE_EXIT
			{
				AudioEditorModule.SetRestrictedMode(bWasRestricted);
			};
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AddMarker(Source, TEXT("Hit"), 0); }), TEXT("isn't available"));
		});
	});

	Describe(TEXT("AnalyzeLoudness"), [this]()
	{
		// The source is a 440 Hz sine at half scale, so its peak is -6 dBFS and its loudness about -9.7 LUFS.
		It(TEXT("measures a wave without transformations as imported"), [this]()
		{
			Source->Transformations.Reset();
			Source->SetLoudnessValues(0.f, 0.f);
			TestEqual(TEXT("Raised error"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			TestEqual(TEXT("Sample peak dB"), Source->SamplePeakDB, -6.02f, 0.05f);
			TestEqual(TEXT("LUFS"), Source->LUFS, -9.7f, 0.5f);
		});

		It(TEXT("measures a wave after its transformations"), [this]()
		{
			Source->Transformations.Reset();
			Subsystem->AnalyzeLoudness(Source);
			const float UntransformedLUFS = Source->LUFS;

			// Peak-normalizing to 0 dBFS adds about 6 dB to the half-scale sine. MaxGain defaults to 0, which would apply none.
			UWaveformTransformationNormalize* Normalize = NewObject<UWaveformTransformationNormalize>(Source);
			FFloatProperty* MaxGainProperty = FindFProperty<FFloatProperty>(UWaveformTransformationNormalize::StaticClass(), TEXT("MaxGain"));
			if (!TestNotNull(TEXT("MaxGain property"), MaxGainProperty))
			{
				return;
			}
			MaxGainProperty->SetPropertyValue_InContainer(Normalize, 12.f);
			Source->Transformations = { Normalize };

			TestEqual(TEXT("Raised error"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			TestEqual(TEXT("Sample peak dB"), Source->SamplePeakDB, 0.f, 0.05f);
			TestEqual(TEXT("LUFS gain over the untransformed wave"), Source->LUFS - UntransformedLUFS, 6.02f, 0.1f);
		});

		It(TEXT("weighs a quad wave's surround channels as surrounds"), [this]()
		{
			const FScopedCVar<bool> WeightBySourceLayout(TEXT("au.Loudness.WeightChannelsBySourceLayout"), true);

			Source->Transformations.Reset();
			TestEqual(TEXT("Raised error for the mono wave"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			const float MonoLUFS = Source->LUFS;

			// A surround weighs sqrt(2), +1.51 dB.
			for (const int32 SurroundChannel : { 2, 3 })
			{
				USoundWave* Quad = MakeQuadWave({ SurroundChannel });
				TestEqual(TEXT("Raised error"), CaptureRaised([this, Quad]() { Subsystem->AnalyzeLoudness(Quad); }), FString());
				TestEqual(*FString::Printf(TEXT("LUFS of the sine on quad channel %d over the mono sine"), SurroundChannel), Quad->LUFS - MonoLUFS, 1.505f, 0.05f);
			}
		});

		It(TEXT("weighs quad channels by the mixer's channel order with the source layout killswitch off"), [this]()
		{
			const FScopedCVar<bool> WeightBySourceLayout(TEXT("au.Loudness.WeightChannelsBySourceLayout"), false);

			Source->Transformations.Reset();
			TestEqual(TEXT("Raised error for the mono wave"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			const float MonoLUFS = Source->LUFS;

			// The third slot of the mixer's order is the center, which weighs 1.
			USoundWave* Quad = MakeQuadWave({ 2 });
			TestEqual(TEXT("Raised error for the quad wave"), CaptureRaised([this, Quad]() { Subsystem->AnalyzeLoudness(Quad); }), FString());
			TestEqual(TEXT("LUFS of the sine on quad channel 2 over the mono sine"), Quad->LUFS - MonoLUFS, 0.f, 0.05f);
		});

		It(TEXT("measures an ambisonic wave on W alone, wherever the sound is"), [this]()
		{
			const FScopedCVar<bool> WeightBySourceLayout(TEXT("au.Loudness.WeightChannelsBySourceLayout"), true);

			Source->Transformations.Reset();
			TestEqual(TEXT("Raised error for the mono wave"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			const float MonoLUFS = Source->LUFS;

			// AmbiX keeps W, Y, Z, X in the quad slots. A sound straight ahead, to the left or overhead has the same signal
			// in W and in X, Y or Z.
			for (const int32 DirectionChannel : { 3, 1, 2 })
			{
				USoundWave* Ambisonic = MakeQuadWave({ 0, DirectionChannel });
				Ambisonic->bIsAmbisonics = true;
				TestEqual(TEXT("Raised error for the ambisonic wave"), CaptureRaised([this, Ambisonic]() { Subsystem->AnalyzeLoudness(Ambisonic); }), FString());
				TestEqual(*FString::Printf(TEXT("LUFS of the sine on W and ambisonic channel %d over the mono sine"), DirectionChannel), Ambisonic->LUFS - MonoLUFS, 0.f, 0.05f);
			}
		});

		It(TEXT("weighs an ambisonic wave's channels by the mixer's channel order with the source layout killswitch off"), [this]()
		{
			const FScopedCVar<bool> WeightBySourceLayout(TEXT("au.Loudness.WeightChannelsBySourceLayout"), false);

			Source->Transformations.Reset();
			TestEqual(TEXT("Raised error for the mono wave"), CaptureRaised([this]() { Subsystem->AnalyzeLoudness(Source); }), FString());
			const float MonoLUFS = Source->LUFS;

			// W and Y sit in the front left and front right slots, which weigh 1 each, +3.01 dB.
			USoundWave* Ambisonic = MakeQuadWave({ 0, 1 });
			Ambisonic->bIsAmbisonics = true;
			TestEqual(TEXT("Raised error for the ambisonic wave"), CaptureRaised([this, Ambisonic]() { Subsystem->AnalyzeLoudness(Ambisonic); }), FString());
			TestEqual(TEXT("LUFS of the sine on W and Y over the mono sine"), Ambisonic->LUFS - MonoLUFS, 3.01f, 0.05f);
		});

		It(TEXT("can be undone"), [this]()
		{
			// Saved assets are transactional; the spec's in-memory source isn't by default.
			Source->SetFlags(RF_Transactional);
			Source->SetLoudnessValues(0.f, 0.f);
			Subsystem->AnalyzeLoudness(Source);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("Sample peak dB after undo"), Source->SamplePeakDB, 0.f);
			TestEqual(TEXT("LUFS after undo"), Source->LUFS, 0.f);
		});

		It(TEXT("raises for a null wave"), [this]()
		{
			ExpectRaisesContaining(CaptureRaised([this]() { Subsystem->AnalyzeLoudness(nullptr); }), TEXT("AnalyzeLoudness: SoundWave must not be None"));
		});

		It(TEXT("raises for a wave with no imported audio"), [this]()
		{
			USoundWave* Procedural = NewObject<USoundWaveProcedural>();
			ExpectRaisesContaining(CaptureRaised([this, Procedural]() { Subsystem->AnalyzeLoudness(Procedural); }), TEXT("has no imported audio"));
		});

		It(TEXT("raises when the imported audio can't be read"), [this]()
		{
			AddExpectedMessagePlain(TEXT("could not import raw PCM data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			USoundWave* NoData = NewObject<USoundWave>();
			NoData->TotalSamples = SampleRate;
			ExpectRaisesContaining(CaptureRaised([this, NoData]() { Subsystem->AnalyzeLoudness(NoData); }), TEXT("couldn't read the imported audio"));
			TestEqual(TEXT("LUFS"), NoData->LUFS, 0.f);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
