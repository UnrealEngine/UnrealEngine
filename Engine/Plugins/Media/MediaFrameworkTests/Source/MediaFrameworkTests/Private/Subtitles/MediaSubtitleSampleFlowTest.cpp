// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "IMediaOverlaySample.h"
#include "IMediaTimeSource.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerTestFakes.h"
#include "MediaSampleQueue.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::MediaFrameworkTests::SubtitleSampleFlow
{
	const FTimespan FrameDuration = FTimespan::FromMilliseconds(100);

	/** A subtitle cue as a player plug-in delivers it. */
	class FFakeSubtitleSample : public IMediaOverlaySample
	{
	public:

		FFakeSubtitleSample(const FString& InText, const FTimespan& InTime, const FTimespan& InDuration)
			: Text(FText::FromString(InText))
			, Time(InTime)
			, Duration(InDuration)
		{
		}

		virtual FTimespan GetDuration() const override
		{
			return Duration;
		}

		virtual TOptional<FVector2D> GetPosition() const override
		{
			return TOptional<FVector2D>();
		}

		virtual FText GetText() const override
		{
			return Text;
		}

		virtual FMediaTimeStamp GetTime() const override
		{
			return FMediaTimeStamp(Time, 0, 0);
		}

		virtual EMediaOverlaySampleType GetType() const override
		{
			return EMediaOverlaySampleType::Subtitle;
		}

	private:

		FText Text;
		FTimespan Time;
		FTimespan Duration;
	};
}


/** Subtitle cues from a player plug-in to the subtitle sinks of the media player (the data a subtitle display reads). */
BEGIN_DEFINE_SPEC(FMediaSubtitleSampleFlowSpec, "Media.Subtitles.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaSubtitleSampleFlowSpec)

void FMediaSubtitleSampleFlowSpec::Define()
{
	using namespace UE::MediaTestSupport;
	using namespace UE::MediaFrameworkTests::SubtitleSampleFlow;

	Describe(TEXT("Facade"), [this]()
	{
		It(TEXT("DueCuesReachTheSinkOnceInOrderWithTheirText"), [this]()
		{
			FPlayerTestRig Rig(*this);
			if (!Rig.IsReady())
			{
				return;
			}
			FFakePlayerFactory& Factory = Rig.AddFactory(FName("MpcSubtitlePlayer"), TEXT("mpcsubtitles://"));
			UMediaPlayer* MediaPlayer = Rig.CreateMediaPlayer(/*bInPlayOnOpen*/ true);

			// The playback clock follows the video frames delivered to a video sink.
			Rig.AddVideoSink(MediaPlayer);
			const TSharedRef<FMediaOverlaySampleQueue, ESPMode::ThreadSafe> SubtitleSink = MakeShared<FMediaOverlaySampleQueue, ESPMode::ThreadSafe>();
			MediaPlayer->GetPlayerFacade()->AddSubtitleSampleSink(SubtitleSink);

			TestTrue(TEXT("The media opens"), MediaPlayer->OpenSource(Rig.MakeSource(TEXT("mpcsubtitles://clip"))));
			const TSharedPtr<FFakeMediaPlayer, ESPMode::ThreadSafe> FakePlayer = Factory.LastPlayer.Pin();
			if (!TestValid(TEXT("The fake player opened the media"), FakePlayer))
			{
				return;
			}
			for (int32 FrameIndex = 0; FrameIndex < 10; ++FrameIndex)
			{
				FakePlayer->AddVideoFrame(FrameDuration * FrameIndex, FrameDuration);
			}
			const TCHAR* CueTexts[2] = { TEXT("first cue"), TEXT("second cue") };
			const FTimespan CueStarts[2] = { FTimespan::Zero(), FTimespan::FromMilliseconds(550) };
			const FTimespan CueDurations[2] = { FTimespan::FromMilliseconds(300), FTimespan::FromMilliseconds(350) };
			for (int32 Cue = 0; Cue < 2; ++Cue)
			{
				FakePlayer->GetFakeSamples().AddSubtitle(MakeShared<FFakeSubtitleSample, ESPMode::ThreadSafe>(CueTexts[Cue], CueStarts[Cue], CueDurations[Cue]));
			}

			// Each cue reaches the sink less than one frame before or after its start.
			FTimespan ArrivalTimes[2] = { FTimespan::MinValue(), FTimespan::MinValue() };
			for (int32 Frame = 0; Frame < 9; ++Frame)
			{
				Rig.Tick(1, FrameDuration);
				for (int32 Cue = 0; Cue < 2; ++Cue)
				{
					if ((SubtitleSink->Num() > Cue) && (ArrivalTimes[Cue] == FTimespan::MinValue()))
					{
						ArrivalTimes[Cue] = MediaPlayer->GetTime();
					}
				}
			}
			for (int32 Cue = 0; Cue < 2; ++Cue)
			{
				TestTrue(FString::Printf(TEXT("Cue %d (start %.3f s) reaches the sink within one frame of its start (it arrived at %.3f s)"), Cue, CueStarts[Cue].GetTotalSeconds(), ArrivalTimes[Cue].GetTotalSeconds()),
					(ArrivalTimes[Cue] > CueStarts[Cue] - FrameDuration) && (ArrivalTimes[Cue] < CueStarts[Cue] + FrameDuration));
			}

			TArray<TSharedPtr<IMediaOverlaySample, ESPMode::ThreadSafe>> Received;
			TSharedPtr<IMediaOverlaySample, ESPMode::ThreadSafe> Sample;
			while (SubtitleSink->Dequeue(Sample))
			{
				Received.Add(Sample);
			}
			if (!TestEqual(TEXT("Each cue reaches the subtitle sink once"), Received.Num(), 2))
			{
				return;
			}
			for (int32 Cue = 0; Cue < 2; ++Cue)
			{
				TestEqualSensitive(FString::Printf(TEXT("Cue %d comes in order, with its text"), Cue), *Received[Cue]->GetText().ToString(), CueTexts[Cue]);
				TestEqual(FString::Printf(TEXT("Cue %d keeps its start time"), Cue), Received[Cue]->GetTime().Time, CueStarts[Cue]);
				TestEqual(FString::Printf(TEXT("Cue %d keeps its duration"), Cue), Received[Cue]->GetDuration(), CueDurations[Cue]);
				TestTrue(FString::Printf(TEXT("Cue %d keeps its type"), Cue), Received[Cue]->GetType() == EMediaOverlaySampleType::Subtitle);
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
