// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundAudioFormats.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioFormatReleasedChannelTest, "Audio.Metasound.AbsentInputs.MultichannelFormatTakesAReleasedChannel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioFormatReleasedChannelTest::RunTest(const FString&)
{
	using namespace Metasound;

	const EngineTest::FScopedBufferTableLever Lever(1);
	UTEST_TRUE(TEXT("Buffer table lever found"), Lever.IsValid());

	FOperatorSettings Settings(48000, 100.f);
	Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock(), TEXT("MultichannelFormatReleasedChannelTest"));
	Settings.SetAudioBufferTable(Table.Get());

	// One channel written, one written and then released, as an upstream early-out leaves it.
	FAudioBufferWriteRef Written = FAudioBufferWriteRef::CreateNew(Settings);
	FAudioBufferWriteRef Released = FAudioBufferWriteRef::CreateNew(Settings);
	Audio::ArraySetToConstantInplace(Written->GetOrCreateView(), 0.5f);
	Audio::ArraySetToConstantInplace(Released->GetOrCreateView(), 0.5f);
	Released->Zero();
	UTEST_TRUE(TEXT("The released channel is absent"), Released->IsAbsent());
	UTEST_FALSE(TEXT("The written channel is present"), Written->IsAbsent());

	const FAudioBufferWriteRef WriteRefs[] = { Released, Written };
	const FMultichannelAudioFormat Format(WriteRefs);
	UTEST_EQUAL(TEXT("Both channels are kept"), Format.GetNumChannels(), 2);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
