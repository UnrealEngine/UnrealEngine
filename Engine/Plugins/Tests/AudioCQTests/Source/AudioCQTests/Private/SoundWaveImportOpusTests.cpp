// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "SoundWaveImportTestBase.h"

SOUND_WAVE_IMPORT_TEST(SoundWaveImportOpus)
{
	TEST_METHOD(MonoOpusImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Opus"), TEXT("Mono_48k.opus"), 1, 48000, 48000);
	}

	TEST_METHOD(StereoOpusImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Opus"), TEXT("Stereo_48k.opus"), 2, 48000, 48000);
	}

	// Opus only runs at 8, 12, 16, 24 and 48 kHz. libsndfile decodes at the lowest of those at or above the rate in the Opus header,
	// so a 44.1 kHz source imports at 48 kHz and a 22.05 kHz source imports at 24 kHz.
	TEST_METHOD(Stereo44kHzOpusImportsAt48kHz)
	{
		ImportAndAssertProperties(TEXT("Opus"), TEXT("Stereo_44k.opus"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo22kHzOpusImportsAt24kHz)
	{
		ImportAndAssertProperties(TEXT("Opus"), TEXT("Stereo_22k.opus"), 2, 24000, 24000);
	}

	TEST_METHOD(StereoOpusMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Opus"), TEXT("Stereo_48k.opus"), { 0, 1 });
	}

	// Opus mapping family 1 uses Vorbis channel order, and Vorbis quad order (FL FR RL RR) matches WAV order
	TEST_METHOD(QuadOpusMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Opus"), TEXT("Quad_48k.opus"), { 0, 1, 2, 3 });
	}

	// Opus mapping family 1 stores 5.1 and 7.1 in Vorbis channel order; the importer reorders them into WAV order.
	TEST_METHOD(Surround5Point1OpusMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Opus"), TEXT("Surround5Point1_48k.opus"), { 0, 1, 2, 3, 4, 5 });
	}

	TEST_METHOD(Surround7Point1OpusMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Opus"), TEXT("Surround7Point1_48k.opus"), { 0, 1, 2, 3, 4, 5, 6, 7 });
	}

	TEST_METHOD(ThreeChannelOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("ThreeChannel_48k.opus"), TEXT("has unsupported number of channels 3"));
	}

	TEST_METHOD(FiveChannelOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("FiveChannel_48k.opus"), TEXT("has unsupported number of channels 5"));
	}

	TEST_METHOD(SevenChannelOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("SevenChannel_48k.opus"), TEXT("has unsupported number of channels 7"));
	}

	TEST_METHOD(EmptyOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("Empty.opus"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(GarbageOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("Garbage.opus"), TEXT("Failed to initialize sound file"));
	}

	// libsndfile reads the final Ogg page to find the clip length, so a cut file is rejected as malformed rather than partially imported
	TEST_METHOD(TruncatedOpusFailsToImport)
	{
		ImportAndAssertFails(TEXT("Opus"), TEXT("Truncated.opus"), TEXT("Failed to initialize sound file"));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
