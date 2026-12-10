// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "SoundWaveImportTestBase.h"

SOUND_WAVE_IMPORT_TEST(SoundWaveImportFlac)
{
	TEST_METHOD(MonoFlacImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Flac"), TEXT("Mono_48k.flac"), 1, 48000, 48000);
	}

	TEST_METHOD(StereoFlacImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Flac"), TEXT("Stereo_48k.flac"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo44kHzFlacImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Flac"), TEXT("Stereo_44k.flac"), 2, 44100, 44100);
	}

	TEST_METHOD(Stereo24BitFlacImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Flac"), TEXT("Stereo_48k_24Bit.flac"), 2, 48000, 48000);
	}

	TEST_METHOD(StereoFlacMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Flac"), TEXT("Stereo_48k.flac"), { 0, 1 });
	}

	TEST_METHOD(QuadFlacMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Flac"), TEXT("Quad_48k.flac"), { 0, 1, 2, 3 });
	}

	TEST_METHOD(Surround5Point1FlacMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Flac"), TEXT("Surround5Point1_48k.flac"), { 0, 1, 2, 3, 4, 5 });
	}

	TEST_METHOD(Surround7Point1FlacMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Flac"), TEXT("Surround7Point1_48k.flac"), { 0, 1, 2, 3, 4, 5, 6, 7 });
	}

	TEST_METHOD(ThreeChannelFlacFailsToImport)
	{
		ImportAndAssertFails(TEXT("Flac"), TEXT("ThreeChannel_48k.flac"), TEXT("has unsupported number of channels 3"));
	}

	TEST_METHOD(FiveChannelFlacFailsToImport)
	{
		ImportAndAssertFails(TEXT("Flac"), TEXT("FiveChannel_48k.flac"), TEXT("has unsupported number of channels 5"));
	}

	TEST_METHOD(SevenChannelFlacFailsToImport)
	{
		ImportAndAssertFails(TEXT("Flac"), TEXT("SevenChannel_48k.flac"), TEXT("has unsupported number of channels 7"));
	}

	TEST_METHOD(EmptyFlacFailsToImport)
	{
		ImportAndAssertFails(TEXT("Flac"), TEXT("Empty.flac"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(GarbageFlacFailsToImport)
	{
		ImportAndAssertFails(TEXT("Flac"), TEXT("Garbage.flac"), TEXT("Failed to initialize sound file"));
	}

	// The STREAMINFO header still reports the full clip; only the frames before the cut decode
	TEST_METHOD(TruncatedFlacImportsTheAudioThatIsPresent)
	{
		ImportAndAssertShorterThan(TEXT("Flac"), TEXT("Truncated.flac"), 48000);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
