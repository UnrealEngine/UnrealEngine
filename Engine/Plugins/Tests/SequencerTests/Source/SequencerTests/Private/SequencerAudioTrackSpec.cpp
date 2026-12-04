// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerAudioTrackSpec.h"

#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "LevelSequence.h"
#include "Misc/QualifiedFrameTime.h"
#include "Misc/ScopedCVar.h"
#include "ModularTest.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneAudioSection.h"
#include "SequencerTestHelpers.h"
#include "Sound/SoundBase.h"
#include "Tracks/MovieSceneAudioTrack.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SequencerAudioTrackSpec)

#define LOCTEXT_NAMESPACE "SequencerAudioTrackSpec"

// Automates QMetry UE-TC-13225, Sequencer - Audio Track - Basics.
namespace UE::SequencerTests::AudioTrack
{
	// The case's test sounds, migrated from the QASequencer project into this plugin.
	const TCHAR* const ChannelsMetaSoundPath = TEXT("/SequencerTests/AudioTrack/Channels_MSS.Channels_MSS");
	const TCHAR* const ChannelsSoundWavePath = TEXT("/SequencerTests/AudioTrack/Channels_SoundWave.Channels_SoundWave");
	const TCHAR* const ChannelsSoundCuePath = TEXT("/SequencerTests/AudioTrack/Channels_SoundCue.Channels_SoundCue");

	// The console setting that picks between the Repeating property (on, the default) and the legacy Looping property (off).
	const TCHAR* const UseRepeatingCVarName = TEXT("Sequencer.Audio.UseRepeating");

	// The audio section properties the case sets in the Details panel.
	const FName RepeatingPropertyName(TEXT("bRepeating"));
	const FName LoopingPropertyName(TEXT("bLooping"));
	const FName StartFrameOffsetPropertyName(TEXT("StartFrameOffset"));

	// Each test only edits one small sequence, so 60 seconds is far more than a phase needs, even on a loaded machine.
	constexpr float PhaseTimeoutSeconds = 60.0f;

	// The display rate and playback end frame the QMetry case uses.
	const FFrameRate DisplayRate(30, 1);
	constexpr int32 PlaybackEndFrame = 750;

	// Channels_SoundWave is 12.5 seconds long, so it plays for 375 frames at 30 fps.
	constexpr int32 WaveLengthFrames = 375;

	// The Start Frame Offset, trim, move and split frames the case uses.
	constexpr int32 StartOffsetFrames = 35;
	constexpr int32 TrimmedStartFrame = 120;
	constexpr int32 ThreeSoundsFrame = 60;
	constexpr int32 TrimRightFrame = 180;
	constexpr int32 TrimLeftFrame = 60;
	constexpr int32 SplitFrame = 120;

	// Which side TrimSection cuts, and the Sequencer default of keeping keys outside the new range.
	constexpr bool bTrimLeft = true;
	constexpr bool bTrimRight = false;
	constexpr bool bDeleteKeysWhenTrimming = false;

	/**
	* Makes a trim or split time at a display frame of a movie scene.
	*
	* @param MovieScene The movie scene whose rates are used.
	* @param DisplayFrame The frame number at the display rate.
	*
	* @return The time at the tick resolution, qualified with it.
	*/
	FQualifiedFrameTime AtDisplayFrame(const UMovieScene& MovieScene, int32 DisplayFrame)
	{
		return FQualifiedFrameTime(FFrameTime(DisplayFrameToTick(MovieScene, DisplayFrame)), MovieScene.GetTickResolution());
	}

	/**
	* Sets a property the way a Details panel edit does: records the object for undo, sets the value between
	* PreEditChange and PostEditChangeProperty, so the object's own edit handling (clamps, derived state) runs.
	*
	* @param Object The object to edit.
	* @param PropertyName The name of the property on the object's class.
	* @param Value The new value; its type must match the property's.
	*
	* @return False if the class has no property of that name and size, so nothing was set.
	*/
	template<typename ValueType>
	bool EditProperty(UObject& Object, FName PropertyName, const ValueType& Value)
	{
		FProperty* Property = FindFProperty<FProperty>(Object.GetClass(), PropertyName);
		if (!Property || Property->GetElementSize() != sizeof(ValueType))
		{
			return false;
		}

		Object.Modify();
		Object.PreEditChange(Property);
		Property->SetValue_InContainer(&Object, &Value);
		FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
		Object.PostEditChangeProperty(ChangedEvent);
		return true;
	}

	/**
	* Reads the current value of a boolean console variable.
	*
	* @param Name The console variable's name.
	*
	* @return The value, or an unset optional if no such console variable exists.
	*/
	TOptional<bool> GetBoolCVar(const TCHAR* Name)
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
		return CVar ? TOptional<bool>(CVar->GetBool()) : TOptional<bool>();
	}
}

EMTFTestContext USequencerAudioTrackSpec::GetRequiredContext_Implementation() const
{
	return EMTFTestContext::Editor;
}

float USequencerAudioTrackSpec::GetPhaseTimeout_Implementation() const
{
	return UE::SequencerTests::AudioTrack::PhaseTimeoutSeconds;
}

void USequencerAudioTrackSpec::Define()
{
	using namespace UE::SequencerTests;
	using namespace UE::SequencerTests::AudioTrack;

	BeforeEach([this]()
	{
		// Load the case's three test sounds and stop if any is missing.
		ChannelsMetaSound = LoadObject<USoundBase>(nullptr, ChannelsMetaSoundPath);
		ChannelsSoundWave = LoadObject<USoundBase>(nullptr, ChannelsSoundWavePath);
		ChannelsSoundCue = LoadObject<USoundBase>(nullptr, ChannelsSoundCuePath);
		TEST_REQUIRE_VALID(TEXT("Channels_MSS loaded from the plugin"), ChannelsMetaSound.Get());
		TEST_REQUIRE_VALID(TEXT("Channels_SoundWave loaded from the plugin"), ChannelsSoundWave.Get());
		TEST_REQUIRE_VALID(TEXT("Channels_SoundCue loaded from the plugin"), ChannelsSoundCue.Get());

		// Make a new Level Sequence in its own package (not the transient one, so the undo buffer records edits to it).
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SequencerTests/AudioTrack_%s"), *FGuid::NewGuid().ToString()));
		Sequence = NewObject<ULevelSequence>(Package, TEXT("AudioTrack_LevelSequence"), RF_Transactional);
		Sequence->Initialize();
		TEST_REQUIRE_VALID(TEXT("Level Sequence has a movie scene"), Sequence->GetMovieScene());

		// Give it the case's 30 fps display rate and 0-750 playback range.
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		MovieScene->SetDisplayRate(DisplayRate);
		MovieScene->SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));
	});

	AfterEach([this]()
	{
		// Drop the undo history, so no transaction keeps this test's sequence alive or lets a later Undo reach it.
		if (GEditor)
		{
			GEditor->ResetTransaction(LOCTEXT("SequencerAudioTrackSpecCleanup", "Sequencer Audio Track test cleanup"));
		}

		// Let garbage collection free the temporary package and sequence; nothing saves them.
		if (Sequence)
		{
			Sequence->GetPackage()->MarkAsGarbage();
			Sequence->MarkAsGarbage();
		}

		Sequence = nullptr;
		ChannelsMetaSound = nullptr;
		ChannelsSoundWave = nullptr;
		ChannelsSoundCue = nullptr;
	});

	Describe(TEXT("Audio Track Basics"), [this]()
	{
		It(TEXT("Should add one Audio track with no sections when an Audio track is added"), [this]()
		{
			// Add the Audio track.
			UMovieScene* MovieScene = Sequence->GetMovieScene();
			const UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
			TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);

			// The sequence has just that track, and it's empty.
			TEST_ASSERT_EQUAL_INT(TEXT("Sequence has one track"), MovieScene->GetTracks().Num(), 1);
			TEST_ASSERT_EQUAL_INT(TEXT("Audio track has no sections"), Track->GetAllSections().Num(), 0);
		});

		It(TEXT("Should add a section at frame 0 that uses Channels_MSS when the MetaSound is added at frame 0"), [this]()
		{
			UMovieScene* MovieScene = Sequence->GetMovieScene();
			UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
			TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);

			// Add the MetaSound at frame 0.
			const UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsMetaSound, FFrameNumber(0)));
			TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);

			// One section, at frame 0, playing the MetaSound.
			TEST_ASSERT_EQUAL_INT(TEXT("Track has one section"), Track->GetAllSections().Num(), 1);
			TEST_ASSERT_EQUAL_INT(TEXT("Section starts at frame 0"), TickToDisplayFrame(*MovieScene, Section->GetInclusiveStartFrame()), 0);
			TEST_ASSERT_TRUE(TEXT("Section uses Channels_MSS"), Section->GetSound() == ChannelsMetaSound);
		});

		It(TEXT("Should remove the section when Undo is used and bring it back with the same sound and range when Redo is used"), [this]()
		{
			UMovieScene* MovieScene = Sequence->GetMovieScene();
			UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
			TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
			TEST_REQUIRE_VALID(TEXT("Editor available for Undo and Redo"), GEditor);

			// Add the MetaSound the way the track's +Audio menu does (FAudioTrackEditor): an "Add Audio" transaction that
			// records the track, then AddNewSound. The menu itself needs an open Sequencer, which this headless test doesn't have.
			{
				const FScopedTransaction Transaction(LOCTEXT("AddAudio", "Add Audio"));
				Track->Modify();
				Track->AddNewSound(ChannelsMetaSound, FFrameNumber(0));
			}
			TEST_REQUIRE_EQUAL_INT(TEXT("Track has one section before Undo"), Track->GetAllSections().Num(), 1);
			const TRange<FFrameNumber> AddedRange = Track->GetAllSections()[0]->GetRange();

			// Undo takes the section away but keeps the track.
			TEST_REQUIRE_TRUE(TEXT("Undo ran"), GEditor->UndoTransaction());
			TEST_ASSERT_EQUAL_INT(TEXT("After Undo the track has no sections"), Track->GetAllSections().Num(), 0);
			TEST_ASSERT_EQUAL_INT(TEXT("After Undo the Audio track is still there"), MovieScene->GetTracks().Num(), 1);

			// Redo brings back the same section.
			TEST_REQUIRE_TRUE(TEXT("Redo ran"), GEditor->RedoTransaction());
			TEST_REQUIRE_EQUAL_INT(TEXT("After Redo the track has one section"), Track->GetAllSections().Num(), 1);
			const UMovieSceneAudioSection* Restored = Cast<UMovieSceneAudioSection>(Track->GetAllSections()[0]);
			TEST_REQUIRE_VALID(TEXT("Restored section is an audio section"), Restored);
			TEST_ASSERT_TRUE(TEXT("After Redo the section uses Channels_MSS"), Restored->GetSound() == ChannelsMetaSound);
			TEST_ASSERT_TRUE(TEXT("After Redo the section has the same range"), Restored->GetRange() == AddedRange);
		});

		Describe(TEXT("One section from frame 0 to 750"), [this]()
		{
			It(TEXT("Should give the section a 0 to 750 range when its end is moved to frame 750"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsMetaSound, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);

				// Move the section's end to frame 750.
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// The section covers 0-750.
				TEST_ASSERT_EQUAL_INT(TEXT("Section starts at frame 0"), TickToDisplayFrame(*MovieScene, Section->GetInclusiveStartFrame()), 0);
				TEST_ASSERT_EQUAL_INT(TEXT("Section ends at frame 750"), TickToDisplayFrame(*MovieScene, Section->GetExclusiveEndFrame()), PlaybackEndFrame);
			});

			It(TEXT("Should use Channels_SoundWave and keep the 0 to 750 range when the sound is changed"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsMetaSound, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Change the section's sound to the SoundWave.
				Section->SetSound(ChannelsSoundWave);

				// It plays the SoundWave over the same range.
				TEST_ASSERT_TRUE(TEXT("Section uses Channels_SoundWave"), Section->GetSound() == ChannelsSoundWave);
				TEST_ASSERT_EQUAL_INT(TEXT("Section still starts at frame 0"), TickToDisplayFrame(*MovieScene, Section->GetInclusiveStartFrame()), 0);
				TEST_ASSERT_EQUAL_INT(TEXT("Section still ends at frame 750"), TickToDisplayFrame(*MovieScene, Section->GetExclusiveEndFrame()), PlaybackEndFrame);
			});

			It(TEXT("Should play the sound once and end at its length when Repeating is off"), [this]()
			{
				// Use the Repeating property for this test, whatever the machine's setting is.
				const FScopedCVar<bool> UseRepeating(UseRepeatingCVarName, true);
				TEST_REQUIRE_TRUE(TEXT("Sequencer.Audio.UseRepeating is on"), GetBoolCVar(UseRepeatingCVarName).Get(false));

				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Untick Repeating as in the Details panel.
				TEST_REQUIRE_TRUE(TEXT("Repeating edited"), EditProperty(*Section, RepeatingPropertyName, false));

				// The sound plays once: it ends at its own length, frame 375, before the section's end at 750.
				TEST_ASSERT_FALSE(TEXT("Section does not repeat"), Section->IsRepeating());
				TEST_ASSERT_FALSE(TEXT("Section does not play past the sound's length"), Section->IsLoopingOrRepeating());
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("Sound ends at its length, frame 375"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames);
				TEST_ASSERT_LT_INT(TEXT("Sound ends before the section does"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), PlaybackEndFrame);
			});

			It(TEXT("Should repeat the sound until the section ends when Repeating is on"), [this]()
			{
				// Use the Repeating property for this test, whatever the machine's setting is.
				const FScopedCVar<bool> UseRepeating(UseRepeatingCVarName, true);
				TEST_REQUIRE_TRUE(TEXT("Sequencer.Audio.UseRepeating is on"), GetBoolCVar(UseRepeatingCVarName).Get(false));

				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Tick Repeating as in the Details panel.
				TEST_REQUIRE_TRUE(TEXT("Repeating edited"), EditProperty(*Section, RepeatingPropertyName, true));

				// The first play still ends at frame 375, and the sound then starts again until the section ends at 750.
				TEST_ASSERT_TRUE(TEXT("Section repeats"), Section->IsRepeating());
				TEST_ASSERT_TRUE(TEXT("Section plays past the sound's length"), Section->IsLoopingOrRepeating());
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("First play ends at frame 375, where the repeat starts"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames);
				TEST_ASSERT_EQUAL_INT(TEXT("Section still ends at frame 750"), TickToDisplayFrame(*MovieScene, Section->GetExclusiveEndFrame()), PlaybackEndFrame);
			});

			It(TEXT("Should play the sound once and end at its length when Looping is off and the Repeating setting is disabled"), [this]()
			{
				// Turn Sequencer.Audio.UseRepeating off for this test only, so the section uses the legacy Looping property.
				const FScopedCVar<bool> UseRepeating(UseRepeatingCVarName, false);
				TEST_REQUIRE_FALSE(TEXT("Sequencer.Audio.UseRepeating is off"), GetBoolCVar(UseRepeatingCVarName).Get(true));

				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Untick Looping as in the Details panel.
				TEST_REQUIRE_TRUE(TEXT("Looping edited"), EditProperty(*Section, LoopingPropertyName, false));

				// The sound plays once: it ends at its own length, frame 375, before the section's end at 750.
				TEST_ASSERT_FALSE(TEXT("Section does not loop"), Section->IsRepeating());
				TEST_ASSERT_FALSE(TEXT("Section does not play past the sound's length"), Section->IsLoopingOrRepeating());
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("Sound ends at its length, frame 375"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames);
				TEST_ASSERT_LT_INT(TEXT("Sound ends before the section does"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), PlaybackEndFrame);
			});

			It(TEXT("Should repeat the sound until the section ends when Looping is on and the Repeating setting is disabled"), [this]()
			{
				// Turn Sequencer.Audio.UseRepeating off for this test only, so the section uses the legacy Looping property.
				const FScopedCVar<bool> UseRepeating(UseRepeatingCVarName, false);
				TEST_REQUIRE_FALSE(TEXT("Sequencer.Audio.UseRepeating is off"), GetBoolCVar(UseRepeatingCVarName).Get(true));

				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Tick Looping as in the Details panel.
				TEST_REQUIRE_TRUE(TEXT("Looping edited"), EditProperty(*Section, LoopingPropertyName, true));

				// The first play still ends at frame 375, and the sound then starts again until the section ends at 750.
				TEST_ASSERT_TRUE(TEXT("Section loops"), Section->IsRepeating());
				TEST_ASSERT_TRUE(TEXT("Section plays past the sound's length"), Section->IsLoopingOrRepeating());
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("First play ends at frame 375, where the loop starts"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames);
				TEST_ASSERT_EQUAL_INT(TEXT("Section still ends at frame 750"), TickToDisplayFrame(*MovieScene, Section->GetExclusiveEndFrame()), PlaybackEndFrame);
			});

			It(TEXT("Should start the sound 35 frames in when the Start Frame Offset is set to 35"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

				// Type 35 into Start Frame Offset as in the Details panel.
				TEST_REQUIRE_TRUE(TEXT("Start Frame Offset edited"), EditProperty(*Section, StartFrameOffsetPropertyName, DisplayFrameToTick(*MovieScene, StartOffsetFrames)));

				// The offset is stored, and the sound now ends 35 frames earlier because it starts 35 frames in.
				TEST_ASSERT_EQUAL_INT(TEXT("Start Frame Offset is 35"), TickToDisplayFrame(*MovieScene, Section->GetStartOffset()), StartOffsetFrames);
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("Sound ends 35 frames earlier, at frame 340"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames - StartOffsetFrames);
			});

			It(TEXT("Should raise the Start Frame Offset from 35 to 155 when the section start is moved from 0 to 120"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);
				Section->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));
				TEST_REQUIRE_TRUE(TEXT("Start Frame Offset edited"), EditProperty(*Section, StartFrameOffsetPropertyName, DisplayFrameToTick(*MovieScene, StartOffsetFrames)));

				// Trim the section's start to frame 120 the way Sequencer's Edit > Trim Section Left does.
				const TSet<UMovieSceneSection*> Selected = { Section };
				const FQualifiedFrameTime TrimTime = AtDisplayFrame(*MovieScene, TrimmedStartFrame);
				TEST_REQUIRE_TRUE(TEXT("Section can be trimmed left at 120"), MovieSceneHelpers::CanTrimSectionLeft(Selected, TrimTime));
				MovieSceneHelpers::TrimSection(Selected, TrimTime, bTrimLeft, bDeleteKeysWhenTrimming);

				// The section covers 120-750, and the offset grows by the 120 frames cut off, so the sound doesn't shift in time.
				TEST_ASSERT_EQUAL_INT(TEXT("Section starts at frame 120"), TickToDisplayFrame(*MovieScene, Section->GetInclusiveStartFrame()), TrimmedStartFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("Section still ends at frame 750"), TickToDisplayFrame(*MovieScene, Section->GetExclusiveEndFrame()), PlaybackEndFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("Start Frame Offset is 155"), TickToDisplayFrame(*MovieScene, Section->GetStartOffset()), StartOffsetFrames + TrimmedStartFrame);
				const TOptional<FFrameNumber> SoundEnd = Section->ComputeDeterministicSoundEndFrame();
				TEST_REQUIRE_TRUE(TEXT("Sound has a known end"), SoundEnd.IsSet());
				TEST_ASSERT_EQUAL_INT(TEXT("Sound still ends at frame 340, so frame 120 plays it from 155 frames in"), TickToDisplayFrame(*MovieScene, SoundEnd.GetValue()), WaveLengthFrames - StartOffsetFrames);
			});

			It(TEXT("Should leave the Audio track with no sections when the section is deleted"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* Section = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("Audio section created"), Section);

				// Delete the section; Sequencer's Delete records the track and removes the section from it.
				Track->Modify();
				Track->RemoveSection(*Section);

				// The track stays, empty.
				TEST_ASSERT_EQUAL_INT(TEXT("Audio track has no sections"), Track->GetAllSections().Num(), 0);
				TEST_ASSERT_EQUAL_INT(TEXT("Audio track is still there"), MovieScene->GetTracks().Num(), 1);
			});
		});

		Describe(TEXT("Three sounds added at frame 60"), [this]()
		{
			It(TEXT("Should make three sections at frame 60 on separate rows when the MetaSound, SoundWave and SoundCue are added at frame 60"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);

				// Add all three sounds at the same frame.
				const FFrameNumber AddFrame = DisplayFrameToTick(*MovieScene, ThreeSoundsFrame);
				const UMovieSceneAudioSection* MetaSoundSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsMetaSound, AddFrame));
				const UMovieSceneAudioSection* WaveSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, AddFrame));
				const UMovieSceneAudioSection* CueSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundCue, AddFrame));
				TEST_REQUIRE_VALID(TEXT("MetaSound section created"), MetaSoundSection);
				TEST_REQUIRE_VALID(TEXT("SoundWave section created"), WaveSection);
				TEST_REQUIRE_VALID(TEXT("SoundCue section created"), CueSection);

				// Three sections that start at 60 and overlap, so each is placed on its own row, each with its own sound.
				TEST_ASSERT_EQUAL_INT(TEXT("Track has three sections"), Track->GetAllSections().Num(), 3);
				TEST_ASSERT_EQUAL_INT(TEXT("MetaSound section starts at frame 60"), TickToDisplayFrame(*MovieScene, MetaSoundSection->GetInclusiveStartFrame()), ThreeSoundsFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("SoundWave section starts at frame 60"), TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame()), ThreeSoundsFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("SoundCue section starts at frame 60"), TickToDisplayFrame(*MovieScene, CueSection->GetInclusiveStartFrame()), ThreeSoundsFrame);
				TEST_ASSERT_TRUE(TEXT("Each section is on its own row"),
					MetaSoundSection->GetRowIndex() != WaveSection->GetRowIndex()
					&& WaveSection->GetRowIndex() != CueSection->GetRowIndex()
					&& MetaSoundSection->GetRowIndex() != CueSection->GetRowIndex());
				TEST_ASSERT_TRUE(TEXT("MetaSound section uses Channels_MSS"), MetaSoundSection->GetSound() == ChannelsMetaSound);
				TEST_ASSERT_TRUE(TEXT("SoundWave section uses Channels_SoundWave"), WaveSection->GetSound() == ChannelsSoundWave);
				TEST_ASSERT_TRUE(TEXT("SoundCue section uses Channels_SoundCue"), CueSection->GetSound() == ChannelsSoundCue);
			});

			It(TEXT("Should keep the SoundWave section length when it is moved to start at frame 0"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* WaveSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, DisplayFrameToTick(*MovieScene, ThreeSoundsFrame)));
				TEST_REQUIRE_VALID(TEXT("SoundWave section created"), WaveSection);
				const int32 LengthBefore = TickToDisplayFrame(*MovieScene, WaveSection->GetExclusiveEndFrame()) - TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame());

				// Drag the section 60 frames earlier, which is what MoveSection does for a section drag.
				WaveSection->MoveSection(-DisplayFrameToTick(*MovieScene, ThreeSoundsFrame));

				// It now starts at 0 and is as long as before.
				TEST_ASSERT_EQUAL_INT(TEXT("SoundWave section starts at frame 0"), TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame()), 0);
				TEST_ASSERT_EQUAL_INT(TEXT("SoundWave section keeps its length"),
					TickToDisplayFrame(*MovieScene, WaveSection->GetExclusiveEndFrame()) - TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame()), LengthBefore);
			});

			It(TEXT("Should give the SoundWave section a 60 to 180 range when it is trimmed right at 180 and left at 60"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* WaveSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("SoundWave section created"), WaveSection);

				// Trim right at 180, then left at 60, the way Sequencer's Edit > Trim Section Right and Left do.
				const TSet<UMovieSceneSection*> Selected = { WaveSection };
				const FQualifiedFrameTime RightTime = AtDisplayFrame(*MovieScene, TrimRightFrame);
				const FQualifiedFrameTime LeftTime = AtDisplayFrame(*MovieScene, TrimLeftFrame);
				TEST_REQUIRE_TRUE(TEXT("Section can be trimmed right at 180"), MovieSceneHelpers::CanTrimSectionRight(Selected, RightTime));
				MovieSceneHelpers::TrimSection(Selected, RightTime, bTrimRight, bDeleteKeysWhenTrimming);
				TEST_REQUIRE_TRUE(TEXT("Section can be trimmed left at 60"), MovieSceneHelpers::CanTrimSectionLeft(Selected, LeftTime));
				MovieSceneHelpers::TrimSection(Selected, LeftTime, bTrimLeft, bDeleteKeysWhenTrimming);

				// The section covers 60-180.
				TEST_ASSERT_EQUAL_INT(TEXT("SoundWave section starts at frame 60"), TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame()), TrimLeftFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("SoundWave section ends at frame 180"), TickToDisplayFrame(*MovieScene, WaveSection->GetExclusiveEndFrame()), TrimRightFrame);
			});

			It(TEXT("Should continue the sound 60 frames on in the second part when the SoundWave section is split at 120"), [this]()
			{
				UMovieScene* MovieScene = Sequence->GetMovieScene();
				UMovieSceneAudioTrack* Track = MovieScene->AddTrack<UMovieSceneAudioTrack>();
				TEST_REQUIRE_VALID(TEXT("Audio track created"), Track);
				UMovieSceneAudioSection* WaveSection = Cast<UMovieSceneAudioSection>(Track->AddNewSound(ChannelsSoundWave, FFrameNumber(0)));
				TEST_REQUIRE_VALID(TEXT("SoundWave section created"), WaveSection);
				const TSet<UMovieSceneSection*> Selected = { WaveSection };
				MovieSceneHelpers::TrimSection(Selected, AtDisplayFrame(*MovieScene, TrimRightFrame), bTrimRight, bDeleteKeysWhenTrimming);
				MovieSceneHelpers::TrimSection(Selected, AtDisplayFrame(*MovieScene, TrimLeftFrame), bTrimLeft, bDeleteKeysWhenTrimming);
				const int32 OffsetBefore = TickToDisplayFrame(*MovieScene, WaveSection->GetStartOffset());

				// Split the 60-180 section at 120 the way Sequencer's Edit > Split Section does.
				const FQualifiedFrameTime SplitTime = AtDisplayFrame(*MovieScene, SplitFrame);
				TEST_REQUIRE_TRUE(TEXT("Section can be split at 120"), MovieSceneHelpers::CanSplitSection(Selected, SplitTime));
				MovieSceneHelpers::SplitSection(Selected, SplitTime, bDeleteKeysWhenTrimming);
				TEST_REQUIRE_EQUAL_INT(TEXT("Track has two sections"), Track->GetAllSections().Num(), 2);
				const UMovieSceneAudioSection* SecondPart = Cast<UMovieSceneAudioSection>(
					Track->GetAllSections()[0] == WaveSection ? Track->GetAllSections()[1] : Track->GetAllSections()[0]);
				TEST_REQUIRE_VALID(TEXT("Split made a second audio section"), SecondPart);

				// The parts cover 60-120 and 120-180, and the second starts the sound 60 frames further in, so playback is seamless.
				TEST_ASSERT_EQUAL_INT(TEXT("First part starts at frame 60"), TickToDisplayFrame(*MovieScene, WaveSection->GetInclusiveStartFrame()), TrimLeftFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("First part ends at frame 120"), TickToDisplayFrame(*MovieScene, WaveSection->GetExclusiveEndFrame()), SplitFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("Second part starts at frame 120"), TickToDisplayFrame(*MovieScene, SecondPart->GetInclusiveStartFrame()), SplitFrame);
				TEST_ASSERT_EQUAL_INT(TEXT("Second part ends at frame 180"), TickToDisplayFrame(*MovieScene, SecondPart->GetExclusiveEndFrame()), TrimRightFrame);
				TEST_ASSERT_TRUE(TEXT("Second part uses Channels_SoundWave"), SecondPart->GetSound() == ChannelsSoundWave);
				TEST_ASSERT_EQUAL_INT(TEXT("First part keeps its offset"), TickToDisplayFrame(*MovieScene, WaveSection->GetStartOffset()), OffsetBefore);
				TEST_ASSERT_EQUAL_INT(TEXT("Second part's offset is 60 frames higher"), TickToDisplayFrame(*MovieScene, SecondPart->GetStartOffset()), OffsetBefore + (SplitFrame - TrimLeftFrame));
			});
		});
	});
}

#undef LOCTEXT_NAMESPACE
