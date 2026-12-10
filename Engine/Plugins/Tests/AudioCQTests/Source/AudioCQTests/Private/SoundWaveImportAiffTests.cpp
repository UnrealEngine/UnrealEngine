// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "SoundWaveImportTestBase.h"

SOUND_WAVE_IMPORT_TEST(SoundWaveImportAiff)
{
	TEST_METHOD(MonoAiffImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Mono_48k.aiff"), 1, 48000, 48000);
	}

	TEST_METHOD(StereoAiffImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Stereo_48k.aiff"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo44kHzAiffImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Stereo_44k.aiff"), 2, 44100, 44100);
	}

	TEST_METHOD(AifExtensionImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Stereo_48k.aif"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo24BitAiffImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Stereo_48k_24Bit.aiff"), 2, 48000, 48000);
	}

	TEST_METHOD(Stereo32BitFloatAiffImportsWithExpectedProperties)
	{
		ImportAndAssertProperties(TEXT("Aiff"), TEXT("Stereo_48k_32BitFloat.aiff"), 2, 48000, 48000);
	}

	TEST_METHOD(StereoAiffMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Aiff"), TEXT("Stereo_48k.aiff"), { 0, 1 });
	}

	TEST_METHOD(QuadAiffMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Aiff"), TEXT("Quad_48k.aiff"), { 0, 1, 2, 3 });
	}

	TEST_METHOD(Surround5Point1AiffMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Aiff"), TEXT("Surround5Point1_48k.aiff"), { 0, 1, 2, 3, 4, 5 });
	}

	TEST_METHOD(Surround7Point1AiffMapsChannelsToExpectedSpeakers)
	{
		ImportAndAssertChannelSources(TEXT("Aiff"), TEXT("Surround7Point1_48k.aiff"), { 0, 1, 2, 3, 4, 5, 6, 7 });
	}

	TEST_METHOD(ThreeChannelAiffFailsToImport)
	{
		ImportAndAssertFails(TEXT("Aiff"), TEXT("ThreeChannel_48k.aiff"), TEXT("has unsupported number of channels 3"));
	}

	TEST_METHOD(FiveChannelAiffFailsToImport)
	{
		ImportAndAssertFails(TEXT("Aiff"), TEXT("FiveChannel_48k.aiff"), TEXT("has unsupported number of channels 5"));
	}

	TEST_METHOD(SevenChannelAiffFailsToImport)
	{
		ImportAndAssertFails(TEXT("Aiff"), TEXT("SevenChannel_48k.aiff"), TEXT("has unsupported number of channels 7"));
	}

	TEST_METHOD(EmptyAiffFailsToImport)
	{
		ImportAndAssertFails(TEXT("Aiff"), TEXT("Empty.aiff"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(GarbageAiffFailsToImport)
	{
		ImportAndAssertFails(TEXT("Aiff"), TEXT("Garbage.aiff"), TEXT("Failed to initialize sound file"));
	}

	TEST_METHOD(TruncatedAiffImportsTheAudioThatIsPresent)
	{
		ImportAndAssertShorterThan(TEXT("Aiff"), TEXT("Truncated.aiff"), 48000);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
