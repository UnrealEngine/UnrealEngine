// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "SoundWaveImportTestBase.h"

SOUND_WAVE_IMPORT_TEST(SoundWaveImportOgg)
{
	TEST_METHOD(MonoOggImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Ogg"), TEXT("Mono_48k.ogg"), 1, 48000, 48000);
	}

	TEST_METHOD(StereoOggImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Ogg"), TEXT("Stereo_48k.ogg"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo44kHzOggImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Ogg"), TEXT("Stereo_44k.ogg"), 2, 44100, 44100);
	}

	TEST_METHOD(Stereo50MillisecondOggImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Ogg"), TEXT("Stereo_48k_50ms.ogg"), 2, 48000, 2400);
	}

	TEST_METHOD(Stereo30SecondOggImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Ogg"), TEXT("Stereo_48k_30s.ogg"), 2, 48000, 1440000);
	}

	TEST_METHOD(StereoOggMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Ogg"), TEXT("Stereo_48k.ogg"), { 0, 1 });
	}

	// Vorbis quad order (FL FR RL RR) matches WAV order
	TEST_METHOD(QuadOggMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Ogg"), TEXT("Quad_48k.ogg"), { 0, 1, 2, 3 });
	}

	// The two tests below pin current behavior, not desired behavior. Vorbis stores 5.1 as FL FC FR RL RR LFE and 7.1 as
	// FL FC FR SL SR RL RR LFE. libsndfile returns channels in that stored order and USoundFactory assigns speakers in WAV order,
	// so center, LFE and the surrounds land on the wrong speakers. If the import path starts reordering Vorbis channels, these
	// should fail and be updated to { 0, 1, 2, 3, 4, 5 } and { 0, 1, 2, 3, 4, 5, 6, 7 }.
	TEST_METHOD(Surround5Point1OggUsesVorbisChannelOrder)
	{
		ImportAndAssertChannelSources(TEXT("Ogg"), TEXT("Surround5Point1_48k.ogg"), { 0, 2, 1, 4, 5, 3 });
	}

	TEST_METHOD(Surround7Point1OggUsesVorbisChannelOrder)
	{
		ImportAndAssertChannelSources(TEXT("Ogg"), TEXT("Surround7Point1_48k.ogg"), { 0, 2, 1, 6, 7, 4, 5, 3 });
	}

	TEST_METHOD(ThreeChannelOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("ThreeChannel_48k.ogg"), TEXT("has unsupported number of channels 3"));
	}

	TEST_METHOD(FiveChannelOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("FiveChannel_48k.ogg"), TEXT("has unsupported number of channels 5"));
	}

	TEST_METHOD(SevenChannelOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("SevenChannel_48k.ogg"), TEXT("has unsupported number of channels 7"));
	}

	TEST_METHOD(EmptyOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("Empty.ogg"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(GarbageOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("Garbage.ogg"), TEXT("Failed to initialize sound file"));
	}

	// libsndfile reads the final Ogg page to find the clip length, so a cut file is rejected as malformed rather than partially imported
	TEST_METHOD(TruncatedOggFailsToImport)
	{
		ImportAndAssertFails(TEXT("Ogg"), TEXT("Truncated.ogg"), TEXT("Failed to initialize sound file"));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
