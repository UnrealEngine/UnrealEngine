// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConstantQNRT.h"
#include "ConstantQNRTFactory.h"
#include "LKFSNRT.h"
#include "LKFSNRTFactory.h"
#include "LoudnessNRT.h"
#include "LoudnessNRTFactory.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Audio::SynesthesiaNRTEmptyResultTestPrivate
{
	/**
	 * Round-trips an analyzer that has a duration but no result. Older engine versions created and kept an
	 * empty, unsorted result here, which crashed the getters while the nonzero duration invited queries.
	 * Returns the loaded analyzer if loading discarded the placeholder result and cleared the duration.
	 */
	template<typename AnalyzerType, typename ResultType>
	AnalyzerType* RoundTripAnalyzerWithoutResult(FAutomationTestBase& InTest)
	{
		AnalyzerType* SourceAnalyzer = NewObject<AnalyzerType>(GetTransientPackage());
		SourceAnalyzer->DurationInSeconds = 1.f;

		TArray<uint8> Bytes;
		FObjectWriter Writer(SourceAnalyzer, Bytes);

		InTest.TestFalse(TEXT("Saving does not create a result"), SourceAnalyzer->template GetResult<ResultType>().IsValid());

		AnalyzerType* LoadedAnalyzer = NewObject<AnalyzerType>(GetTransientPackage());
		FObjectReader Reader(LoadedAnalyzer, Bytes);

		const bool bResultDiscarded = InTest.TestFalse(TEXT("Loading discards the empty result"),
			LoadedAnalyzer->template GetResult<ResultType>().IsValid());
		const bool bDurationCleared = InTest.TestEqual(TEXT("Loading clears the duration"), LoadedAnalyzer->DurationInSeconds, 0.f);

		return (bResultDiscarded && bDurationCleared) ? LoadedAnalyzer : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioSynesthesiaLoudnessNRTEmptyResultTest,
	"Audio.Synesthesia.NRT.LoadWithoutResult.Loudness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioSynesthesiaLoudnessNRTEmptyResultTest::RunTest(const FString& Parameters)
{
	using namespace Audio::SynesthesiaNRTEmptyResultTestPrivate;

	ULoudnessNRT* Analyzer = RoundTripAnalyzerWithoutResult<ULoudnessNRT, Audio::FLoudnessNRTResult>(*this);
	if (!Analyzer)
	{
		return false;
	}

	float Loudness = -1.f;
	Analyzer->GetChannelLoudnessAtTime(0.5f, Audio::FLoudnessNRTResult::ChannelIndexOverall, Loudness);
	TestEqual(TEXT("GetChannelLoudnessAtTime"), Loudness, 0.f);

	Loudness = -1.f;
	Analyzer->GetNormalizedChannelLoudnessAtTime(0.5f, Audio::FLoudnessNRTResult::ChannelIndexOverall, Loudness);
	TestEqual(TEXT("GetNormalizedChannelLoudnessAtTime"), Loudness, 0.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioSynesthesiaLKFSNRTEmptyResultTest,
	"Audio.Synesthesia.NRT.LoadWithoutResult.LKFS",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioSynesthesiaLKFSNRTEmptyResultTest::RunTest(const FString& Parameters)
{
	using namespace Audio::SynesthesiaNRTEmptyResultTestPrivate;

	ULKFSNRT* Analyzer = RoundTripAnalyzerWithoutResult<ULKFSNRT, Audio::FLKFSNRTResult>(*this);
	if (!Analyzer)
	{
		return false;
	}

	float Loudness = -1.f;
	Analyzer->GetChannelLoudnessAtTime(0.5f, Audio::FLKFSNRTResult::ChannelIndexOverall, Loudness);
	TestEqual(TEXT("GetChannelLoudnessAtTime"), Loudness, 0.f);

	TestTrue(TEXT("GetLoudnessData is empty"), Analyzer->GetLoudnessData().IsEmpty());

	const FLKFSNRTResults Datum = Analyzer->GetLoudnessDataAtTime(0.5f);
	TestEqual(TEXT("GetLoudnessDataAtTime timestamp"), Datum.Timestamp, 0.f);
	TestEqual(TEXT("GetLoudnessDataAtTime loudness"), Datum.Loudness, 0.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioSynesthesiaConstantQNRTEmptyResultTest,
	"Audio.Synesthesia.NRT.LoadWithoutResult.ConstantQ",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioSynesthesiaConstantQNRTEmptyResultTest::RunTest(const FString& Parameters)
{
	using namespace Audio::SynesthesiaNRTEmptyResultTestPrivate;

	UConstantQNRT* Analyzer = RoundTripAnalyzerWithoutResult<UConstantQNRT, Audio::FConstantQNRTResult>(*this);
	if (!Analyzer)
	{
		return false;
	}

	TArray<float> ConstantQ = { 1.f };
	Analyzer->GetChannelConstantQAtTime(0.5f, 0, ConstantQ);
	TestTrue(TEXT("GetChannelConstantQAtTime is empty"), ConstantQ.IsEmpty());

	ConstantQ = { 1.f };
	Analyzer->GetNormalizedChannelConstantQAtTime(0.5f, 0, ConstantQ);
	TestTrue(TEXT("GetNormalizedChannelConstantQAtTime is empty"), ConstantQ.IsEmpty());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
