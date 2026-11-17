// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Range.h"
#include "Misc/AutomationTest.h"
#include "Misc/FrameNumber.h"
#include "Misc/Optional.h"
#include "MovieScene.h"
#include "Sections/MovieSceneAudioSection.h"
#include "Sound/SoundWave.h"
#include "Tests/MovieSceneTestDataBuilders.h"
#include "Tracks/MovieSceneAudioTrack.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MovieScene::Test
{
namespace
{

/** A one-shot sound with a known length, so the auto-size range has something to measure. */
USoundWave* MakeTwoSecondSound()
{
	USoundWave* Sound = NewObject<USoundWave>(GetTransientPackage());
	Sound->Duration = 2.0f;
	return Sound;
}

} // namespace
} // namespace UE::MovieScene::Test

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneAudioSectionAutoSizeRangeWithoutMovieSceneTest,
		"Audio.Sequencer.MovieSceneAudioSection.AutoSizeRangeWithoutMovieScene",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieSceneAudioSectionAutoSizeRangeWithoutMovieSceneTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieScene::Test;

	// Scripts can create a section on its own, outside any track or movie scene
	UMovieSceneAudioSection* Section = NewObject<UMovieSceneAudioSection>(GetTransientPackage());
	Section->SetSound(MakeTwoSecondSound());

	TestFalse(TEXT("A section outside a movie scene has no auto-size range"), Section->GetAutoSizeRange().IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneAudioSectionAutoSizeRangeInMovieSceneTest,
		"Audio.Sequencer.MovieSceneAudioSection.AutoSizeRangeInMovieScene",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieSceneAudioSectionAutoSizeRangeInMovieSceneTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieScene::Test;

	UMovieSceneTestSequence* Sequence = NewObject<UMovieSceneTestSequence>(GetTransientPackage());
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
	UMovieSceneSection* Section = Track->AddNewSound(MakeTwoSecondSound(), FFrameNumber(0));
	if (!TestNotNull(TEXT("The track added an audio section"), Section))
	{
		return false;
	}

	const TOptional<TRange<FFrameNumber>> AutoSizeRange = Section->GetAutoSizeRange();
	if (!TestTrue(TEXT("A section in a movie scene has an auto-size range"), AutoSizeRange.IsSet()))
	{
		return false;
	}

	const FFrameNumber SoundLength = MovieScene->GetTickResolution().AsFrameNumber(2.0);
	TestEqual(TEXT("The range starts at the section start"), AutoSizeRange->GetLowerBoundValue(), Section->GetInclusiveStartFrame());
	TestEqual(TEXT("The range is as long as the sound"), AutoSizeRange->GetUpperBoundValue(), Section->GetInclusiveStartFrame() + SoundLength);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
