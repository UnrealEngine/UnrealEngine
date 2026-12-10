// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "SoundWaveImportTestBase.h"

// MP3 only carries mono and stereo, so there are no multichannel fixtures for it. The frame counts below are exact because LAME
// writes its encoder delay and padding into the Xing header, which libsndfile uses to trim the decoded audio.
SOUND_WAVE_IMPORT_TEST(SoundWaveImportMp3)
{
	TEST_METHOD(MonoMp3ImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Mp3"), TEXT("Mono_48k.mp3"), 1, 48000, 48000);
	}

	TEST_METHOD(StereoMp3ImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Mp3"), TEXT("Stereo_48k.mp3"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo44kHzMp3ImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Mp3"), TEXT("Stereo_44k.mp3"), 2, 44100, 44100);
	}

	TEST_METHOD(VariableBitrateMp3ImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Mp3"), TEXT("Stereo_48k_Vbr.mp3"), 2, 48000, 48000);
	}

	TEST_METHOD(Mp3WithId3TagsImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Mp3"), TEXT("Stereo_48k_Id3Tags.mp3"), 2, 48000, 48000);
	}

	TEST_METHOD(StereoMp3MapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Mp3"), TEXT("Stereo_48k.mp3"), { 0, 1 });
	}

	TEST_METHOD(EmptyMp3FailsToImport)
	{
		ImportAndAssertFails(TEXT("Mp3"), TEXT("Empty.mp3"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(GarbageMp3FailsToImport)
	{
		ImportAndAssertFails(TEXT("Mp3"), TEXT("Garbage.mp3"), TEXT("Failed to initialize sound file"));
	}

	// The Xing header still reports the full clip; only the frames before the cut decode
	TEST_METHOD(TruncatedMp3ImportsTheAudioThatIsPresent)
	{
		ImportAndAssertShorterThan(TEXT("Mp3"), TEXT("Truncated.mp3"), 48000);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
