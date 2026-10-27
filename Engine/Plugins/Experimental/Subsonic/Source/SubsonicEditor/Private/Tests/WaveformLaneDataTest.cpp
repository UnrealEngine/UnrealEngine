// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "CQTest.h"
#include "DSP/Dsp.h"
#include "Math/UnrealMathUtility.h"
#include "WaveformLaneData.h"


namespace UE::Subsonic::Editor::Test
{
	namespace WaveformLaneDataTestPrivate
	{
		float ToLinear(int32 Sample)
		{
			return static_cast<float>(Sample) / 32767.0f;
		}
	} // namespace WaveformLaneDataTestPrivate

	TEST_CLASS_WITH_FLAGS(WaveformLaneDataTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(StereoRampDeinterleavesPerChannelMinMax)
		{
			using namespace WaveformLaneDataTestPrivate;

			// Left rises and right falls at a different slope, so a swapped channel or a wrong stride
			// changes every expected peak. Eight frames into four bins puts frames 2k and 2k+1 in bin k.
			constexpr int32 NumFrames = 8;
			constexpr int32 NumBins = 4;
			constexpr uint32 SampleRate = 48000;

			TArray<int16> Pcm;
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				Pcm.Add(static_cast<int16>(Frame * 1000));
				Pcm.Add(static_cast<int16>(Frame * -2000));
			}

			const TSharedRef<FWaveformLaneData> Data = BuildWaveformLaneData(Pcm, 2, SampleRate, NumBins);
			ASSERT_THAT(AreEqual(2, Data->Channels.Num()));
			ASSERT_THAT(AreEqual(NumBins, Data->Channels[0].Maxs.Num()));
			ASSERT_THAT(AreEqual(NumBins, Data->Channels[1].Mins.Num()));
			ASSERT_THAT(AreEqual(SampleRate, Data->SampleRate));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(static_cast<float>(NumFrames) / SampleRate, Data->DurationSeconds)));
			ASSERT_THAT(IsFalse(Data->bHasClipping));

			for (int32 Bin = 0; Bin < NumBins; ++Bin)
			{
				const int32 FirstFrame = Bin * 2;
				const int32 SecondFrame = FirstFrame + 1;
				const FWaveformLanePeaks& Left = Data->Channels[0];
				const FWaveformLanePeaks& Right = Data->Channels[1];

				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(FirstFrame * 1000), Left.Mins[Bin])));
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(SecondFrame * 1000), Left.Maxs[Bin])));
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(SecondFrame * -2000), Right.Mins[Bin])));
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(FirstFrame * -2000), Right.Maxs[Bin])));
			}
		}

		TEST_METHOD(FullScaleSampleSetsClippingFlag)
		{
			const TArray<int16> Quiet = { 0, 12000, -32000, 32000 };
			ASSERT_THAT(IsFalse(BuildWaveformLaneData(Quiet, 1, 48000, 4)->bHasClipping));

			const TArray<int16> PositiveClip = { 0, 32767, 0, 0 };
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(PositiveClip, 1, 48000, 4)->bHasClipping));

			const TArray<int16> NegativeClip = { 0, 0, -32768, 0 };
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(NegativeClip, 1, 48000, 4)->bHasClipping));
		}

		TEST_METHOD(FewerFramesThanBinsYieldsOneBinPerFrame)
		{
			using namespace WaveformLaneDataTestPrivate;

			const TArray<int16> Pcm = { 100, -200, 300, -400, 500 };
			const TSharedRef<FWaveformLaneData> Data = BuildWaveformLaneData(Pcm, 1, 48000);
			ASSERT_THAT(AreEqual(1, Data->Channels.Num()));
			ASSERT_THAT(AreEqual(Pcm.Num(), Data->Channels[0].Maxs.Num()));
			ASSERT_THAT(AreEqual(Pcm.Num(), Data->Channels[0].Mins.Num()));

			for (int32 Frame = 0; Frame < Pcm.Num(); ++Frame)
			{
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(Pcm[Frame]), Data->Channels[0].Mins[Frame])));
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(Pcm[Frame]), Data->Channels[0].Maxs[Frame])));
			}
		}

		TEST_METHOD(TrailingPartialFrameIsIgnored)
		{
			using namespace WaveformLaneDataTestPrivate;

			// Five samples in two channels are two whole frames and a stray sample, which the bins and the duration leave out.
			const TArray<int16> Pcm = { 100, -200, 300, -400, 500 };
			const TSharedRef<FWaveformLaneData> Data = BuildWaveformLaneData(Pcm, 2, 48000);
			ASSERT_THAT(AreEqual(2, Data->Channels.Num()));
			ASSERT_THAT(AreEqual(2, Data->Channels[0].Maxs.Num()));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(2.0f / 48000.0f, Data->DurationSeconds)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(300), Data->Channels[0].Maxs[1])));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ToLinear(-400), Data->Channels[1].Mins[1])));
		}

		TEST_METHOD(DegenerateInputYieldsEmptyData)
		{
			const TArray<int16> Pcm = { 100, -200, 300, -400 };
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(Pcm, 0, 48000)->Channels.IsEmpty()));
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(Pcm, 2, 48000, 0)->Channels.IsEmpty()));
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(TConstArrayView<int16>(Pcm.GetData(), 1), 2, 48000)->Channels.IsEmpty()));
			ASSERT_THAT(IsTrue(BuildWaveformLaneData(TConstArrayView<int16>(), 1, 48000)->Channels.IsEmpty()));
		}

		TEST_METHOD(EnvelopeGainHoldsLevelAcrossFullDuration)
		{
			FWaveformLaneEnvelope Envelope;
			Envelope.LevelLinear = 0.5f;

			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(0.0f, 2.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(1.0f, 2.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(2.0f, 2.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(-0.01f, 2.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(2.01f, 2.0f))));
		}

		TEST_METHOD(EnvelopeGainRampsLinearly)
		{
			FWaveformLaneEnvelope Envelope;
			Envelope.FadeInSeconds = 1.0f;
			Envelope.FadeOutSeconds = 0.5f;

			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(0.0f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(0.5f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f, Envelope.EvaluateGain(1.0f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f, Envelope.EvaluateGain(3.5f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(3.75f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(4.0f, 4.0f))));
		}

		TEST_METHOD(EnvelopeGainIsZeroOutsideWindow)
		{
			FWaveformLaneEnvelope Envelope;
			Envelope.StartSeconds = 1.0f;
			Envelope.EndSeconds = 3.0f;
			Envelope.FadeInSeconds = 0.5f;

			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(0.99f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(1.0f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(1.25f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f, Envelope.EvaluateGain(3.0f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(3.01f, 4.0f))));

			// A window end past the wave's end ramps the bars down by the wave's end, as the outline and the engine do.
			Envelope.EndSeconds = 6.0f;
			Envelope.FadeOutSeconds = 1.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, Envelope.EvaluateGain(3.5f, 4.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, Envelope.EvaluateGain(4.0f, 4.0f))));
		}

		TEST_METHOD(WindowBoundsStayWithinTheWave)
		{
			FWaveformLaneEnvelope Envelope;
			float StartSeconds = -1.0f;
			float EndSeconds = -1.0f;

			// A negative end is the wave's end.
			GetWaveformLaneWindowBounds(Envelope, 4.0f, StartSeconds, EndSeconds);
			ASSERT_THAT(IsTrue(StartSeconds == 0.0f && EndSeconds == 4.0f));

			// A start past the wave's end pins there, and the end never comes before the start.
			Envelope.StartSeconds = 6.0f;
			Envelope.EndSeconds = 5.0f;
			GetWaveformLaneWindowBounds(Envelope, 4.0f, StartSeconds, EndSeconds);
			ASSERT_THAT(IsTrue(StartSeconds == 4.0f && EndSeconds == 4.0f));

			Envelope.StartSeconds = -1.0f;
			Envelope.EndSeconds = 0.0f;
			GetWaveformLaneWindowBounds(Envelope, 4.0f, StartSeconds, EndSeconds);
			ASSERT_THAT(IsTrue(StartSeconds == 0.0f && EndSeconds == 0.0f));
		}

		TEST_METHOD(ClipRuleAtPlusTwelveDecibels)
		{
			const float PlusTwelveDecibels = ::Audio::ConvertToLinear(12.0f);

			// +12 dB is a gain of about 3.98, so full scale is reached between 0.25 and 0.26.
			ASSERT_THAT(IsFalse(IsWaveformBinClipped(0.25f, -0.25f, PlusTwelveDecibels)));
			ASSERT_THAT(IsTrue(IsWaveformBinClipped(0.26f, 0.0f, PlusTwelveDecibels)));
			ASSERT_THAT(IsTrue(IsWaveformBinClipped(0.0f, -0.26f, PlusTwelveDecibels)));

			// A bin that clipped in the source stays flagged even when the envelope attenuates it.
			ASSERT_THAT(IsFalse(IsWaveformBinClipped(0.998f, -0.5f, 1.0f)));
			ASSERT_THAT(IsTrue(IsWaveformBinClipped(0.999f, -0.5f, 0.25f)));
		}

		TEST_METHOD(EnvelopeOutlineRampsBetweenFloorAndLevel)
		{
			FWaveformLaneEnvelope Envelope;
			Envelope.LevelLinear = 0.8f;
			Envelope.FadeInSeconds = 0.5f;
			Envelope.FadeOutSeconds = 1.0f;

			const TArray<FVector2f> Expected = { { 0.0f, 0.0f }, { 0.5f, 0.8f }, { 3.0f, 0.8f }, { 4.0f, 0.0f } };
			const TArray<FVector2f> Outline = BuildWaveformEnvelopeOutline(Envelope, 4.0f);
			ASSERT_THAT(AreEqual(Expected.Num(), Outline.Num()));
			for (int32 Index = 0; Index < Expected.Num(); ++Index)
			{
				ASSERT_THAT(IsTrue(Outline[Index].Equals(Expected[Index], UE_KINDA_SMALL_NUMBER)));
			}

			// Without fades the outline still starts and ends on the floor, rising straight up to the level.
			Envelope.FadeInSeconds = 0.0f;
			Envelope.FadeOutSeconds = 0.0f;
			const TArray<FVector2f> Square = BuildWaveformEnvelopeOutline(Envelope, 4.0f);
			ASSERT_THAT(AreEqual(4, Square.Num()));
			ASSERT_THAT(IsTrue(Square[1].Equals(FVector2f(0.0f, 0.8f), UE_KINDA_SMALL_NUMBER)));
			ASSERT_THAT(IsTrue(Square[2].Equals(FVector2f(4.0f, 0.8f), UE_KINDA_SMALL_NUMBER)));

			ASSERT_THAT(IsTrue(BuildWaveformEnvelopeOutline(Envelope, 0.0f).IsEmpty()));
		}

		TEST_METHOD(EnvelopeOutlineMapsGainToHeight)
		{
			// Zero gain just above the bottom, unity on the centre line once the floor is allowed for, gain 2 near the top.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.93f, GetWaveformLaneEnvelopeY(0.0f), 0.0001f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.505f, GetWaveformLaneEnvelopeY(1.0f), 0.0001f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.08f, GetWaveformLaneEnvelopeY(2.0f), 0.0001f)));

			// A gain past the ceiling pins to it, and the inverse round-trips within range and pins outside it.
			ASSERT_THAT(IsTrue(GetWaveformLaneEnvelopeY(4.0f) == GetWaveformLaneEnvelopeY(2.0f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, GetWaveformLaneEnvelopeLevel(GetWaveformLaneEnvelopeY(0.5f)), 0.0001f)));
			ASSERT_THAT(IsTrue(GetWaveformLaneEnvelopeLevel(1.0f) == 0.0f));
			ASSERT_THAT(IsTrue(GetWaveformLaneEnvelopeLevel(0.0f) == 2.0f));
		}

		TEST_METHOD(LaneDragTakesABarARampOrTheLevel)
		{
			// A 4 s wave played from 1 s to 3 s, a 0.5 s fade-in and a 0.25 s fade-out; bars grabbed 0.1 s either side.
			FWaveformLaneEnvelope Envelope;
			Envelope.StartSeconds = 1.0f;
			Envelope.EndSeconds = 3.0f;
			Envelope.FadeInSeconds = 0.5f;
			Envelope.FadeOutSeconds = 0.25f;

			// With its fade present, a bar moves its bound, from either side of the bar.
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.05f, 0.1f) == EWaveformLaneHandle::WindowStart));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 0.95f, 0.1f) == EWaveformLaneHandle::WindowStart));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 2.95f, 0.1f) == EWaveformLaneHandle::WindowEnd));

			// Past the bar, the ramp sets its fade.
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.3f, 0.1f) == EWaveformLaneHandle::FadeIn));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 2.8f, 0.1f) == EWaveformLaneHandle::FadeOut));

			// Between the ramps the level drags; outside the window beyond the bars, nothing does.
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 2.0f, 0.1f) == EWaveformLaneHandle::Level));
			ASSERT_THAT(IsFalse(FindWaveformLaneHandleAt(Envelope, 4.0f, 0.5f, 0.1f).IsSet()));
			ASSERT_THAT(IsFalse(FindWaveformLaneHandleAt(Envelope, 4.0f, 3.5f, 0.1f).IsSet()));

			// With its fade at zero, the bar draws the fade out, and past it lies the level.
			Envelope.FadeInSeconds = 0.0f;
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.05f, 0.1f) == EWaveformLaneHandle::FadeIn));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.3f, 0.1f) == EWaveformLaneHandle::Level));

			// A ramp shorter than the padding still reaches a padding's width past the bar.
			Envelope.FadeInSeconds = 0.05f;
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.15f, 0.1f) == EWaveformLaneHandle::FadeIn));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.25f, 0.1f) == EWaveformLaneHandle::Level));

			// Where both sides claim the time, the nearer bound decides.
			Envelope.EndSeconds = 1.15f;
			Envelope.FadeInSeconds = 0.0f;
			Envelope.FadeOutSeconds = 0.0f;
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.07f, 0.1f) == EWaveformLaneHandle::FadeIn));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.09f, 0.1f) == EWaveformLaneHandle::FadeOut));

			// An empty window leaves nothing to fade over, so its bar takes the bound on either side, and a drag opens it again.
			Envelope.EndSeconds = 1.0f;
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 0.95f, 0.1f) == EWaveformLaneHandle::WindowStart));
			ASSERT_THAT(IsTrue(FindWaveformLaneHandleAt(Envelope, 4.0f, 1.05f, 0.1f) == EWaveformLaneHandle::WindowEnd));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f, DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, 0.5f, 0.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, DragWaveformLaneHandle(EWaveformLaneHandle::WindowStart, Envelope, 4.0f, -0.5f, 0.0f))));
		}

		TEST_METHOD(LaneDragMovesItsHandleWithinTheWindow)
		{
			FWaveformLaneEnvelope Envelope;
			Envelope.StartSeconds = 1.0f;
			Envelope.EndSeconds = 3.0f;
			Envelope.FadeInSeconds = 0.5f;
			Envelope.FadeOutSeconds = 0.5f;

			// Dragging right lengthens a fade-in and shortens a fade-out, each within the window.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.75f, DragWaveformLaneHandle(EWaveformLaneHandle::FadeIn, Envelope, 4.0f, 0.25f, 0.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.25f, DragWaveformLaneHandle(EWaveformLaneHandle::FadeOut, Envelope, 4.0f, 0.25f, 0.0f))));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::FadeIn, Envelope, 4.0f, -1.0f, 0.0f) == 0.0f));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::FadeOut, Envelope, 4.0f, -5.0f, 0.0f) == 2.0f));

			// A bound moves between the wave's start or end and the other bound, never closer to it than the minimum
			// window, so a drag never empties the window.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.75f, DragWaveformLaneHandle(EWaveformLaneHandle::WindowStart, Envelope, 4.0f, -0.25f, 0.0f))));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::WindowStart, Envelope, 4.0f, -5.0f, 0.0f) == 0.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(3.0f - WaveformLaneMinWindowSeconds, DragWaveformLaneHandle(EWaveformLaneHandle::WindowStart, Envelope, 4.0f, 5.0f, 0.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(3.5f, DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, 0.5f, 0.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f + WaveformLaneMinWindowSeconds, DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, -5.0f, 0.0f))));

			FWaveformLaneEnvelope FromWaveStart = Envelope;
			FromWaveStart.StartSeconds = 0.0f;
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, FromWaveStart, 4.0f, -5.0f, 0.0f) > 0.0f));

			// An end reaching the wave's end reads -1, and one already there moves back from it.
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, 5.0f, 0.0f) == -1.0f));
			Envelope.EndSeconds = -1.0f;
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, 0.0f, 0.0f) == -1.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(3.5f, DragWaveformLaneHandle(EWaveformLaneHandle::WindowEnd, Envelope, 4.0f, -0.5f, 0.0f))));

			// A stored fade longer than the window is measured from the window's length, so a drag shortens it from there.
			FWaveformLaneEnvelope LongFadeEnvelope;
			LongFadeEnvelope.StartSeconds = 1.0f;
			LongFadeEnvelope.EndSeconds = 3.0f;
			LongFadeEnvelope.FadeInSeconds = 5.0f;
			LongFadeEnvelope.FadeOutSeconds = 5.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f, DragWaveformLaneHandle(EWaveformLaneHandle::FadeIn, LongFadeEnvelope, 4.0f, -0.5f, 0.0f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f, DragWaveformLaneHandle(EWaveformLaneHandle::FadeOut, LongFadeEnvelope, 4.0f, 0.5f, 0.0f))));

			// The level follows the vertical travel alone, its outline moving with the pointer, between 0 and gain 2.
			Envelope.LevelLinear = 1.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f, DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, -0.2125f), 0.001f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f, DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 1.0f, 0.0f), 0.001f)));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, 1.0f) == 0.0f));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, -1.0f) == 2.0f));

			// A level above gain 2 (+12 dB here) holds under a press or an upward drag, and follows the pointer once it
			// moves below the ceiling.
			Envelope.LevelLinear = 4.0f;
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, 0.0f) == 4.0f));
			ASSERT_THAT(IsTrue(DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, -0.1f) == 4.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.0f, DragWaveformLaneHandle(EWaveformLaneHandle::Level, Envelope, 4.0f, 0.0f, 0.425f), 0.001f)));
		}

		TEST_METHOD(EnvelopeOutlineFollowsOverlappingFades)
		{
			// The fades overlap across the middle second, where their product stays below the level.
			FWaveformLaneEnvelope Envelope;
			Envelope.FadeInSeconds = 2.5f;
			Envelope.FadeOutSeconds = 2.5f;

			const TArray<FVector2f> Outline = BuildWaveformEnvelopeOutline(Envelope, 4.0f);
			ASSERT_THAT(IsTrue(Outline.Num() > 4));
			ASSERT_THAT(IsTrue(Outline[0].Equals(FVector2f(0.0f, 0.0f), UE_KINDA_SMALL_NUMBER)));
			ASSERT_THAT(IsTrue(Outline.Last().Equals(FVector2f(4.0f, 0.0f), UE_KINDA_SMALL_NUMBER)));

			for (const FVector2f& Point : Outline)
			{
				ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Envelope.EvaluateGain(Point.X, 4.0f), Point.Y) || Point.Y == 0.0f));
				ASSERT_THAT(IsTrue(Point.Y < Envelope.LevelLinear));
			}
		}
	};
} // namespace UE::Subsonic::Editor::Test
