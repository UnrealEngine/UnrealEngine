// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Containers/ArrayView.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/AudioBufferLifetime.h"
#include "HAL/LowLevelMemTracker.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/ScopedCVar.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// FAudioBuffer's invariants, pinned. The view carries the only length worth trusting, and call sites now take theirs
// from it. These check that every other way of reading a buffer still agrees with the view, including the deprecated
// Num() that licensees have for one more release.
//////////////////////////////////////////////////////////////////////////

namespace MetasoundAudioBufferTestsPrivate
{
	using namespace Metasound;

	// Every way of reading a buffer has to report the same length as its view, including the deprecated ones.
	void AllReadsAgreeWithView(FAutomationTestBase& InTest, const FString& InWhat, const FAudioBuffer& InBuffer)
	{
		const int32 Expected = InBuffer.GetView().Num();

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const Audio::FAlignedFloatBuffer& AsContainer = InBuffer;
		const TArrayView<const float> AsArrayView = InBuffer;

		InTest.TestEqual(InWhat + TEXT(": Num()"), InBuffer.Num(), Expected);
		InTest.TestEqual(InWhat + TEXT(": FAlignedFloatBuffer conversion"), AsContainer.Num(), Expected);
		InTest.TestEqual(InWhat + TEXT(": TArrayView conversion"), AsArrayView.Num(), Expected);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	int32 CountNonZero(TArrayView<const float> InView)
	{
		int32 NumNonZero = 0;
		for (const float Sample : InView)
		{
			NumNonZero += (Sample != 0.f) ? 1 : 0;
		}
		return NumNonZero;
	}
}

// A buffer nobody has written still presents a block-length view of silence, so every node that reads before anything
// writes sees zeros rather than nothing. The block length comes from FOperatorSettings, never from the buffer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferReadsAsZerosTest, "Audio.Metasound.DataTypes.AudioBuffer.ReadsAsZerosBeforeWrite", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferReadsAsZerosTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	const FAudioBuffer FromSettings(Settings);
	TestEqual(TEXT("An unwritten buffer reads a block of samples, not zero of them"), FromSettings.GetView().Num(), NumFrames);
	TestEqual(TEXT("An unwritten buffer reads as silence"), CountNonZero(FromSettings.GetView()), 0);

	const FAudioBuffer FromCount(NumFrames);
	TestEqual(TEXT("Explicit count buffer reads that many samples"), FromCount.GetView().Num(), NumFrames);
	TestEqual(TEXT("Explicit count buffer reads as silence"), CountNonZero(FromCount.GetView()), 0);

	return true;
}

// Deprecated Num() and the deprecated container conversions have to keep agreeing with the view for the length of the
// deprecation cycle, or licensee code migrates onto a different answer than it had.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferReadsAgreeOnLengthTest, "Audio.Metasound.DataTypes.AudioBuffer.ReadsAgreeOnLength", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferReadsAgreeOnLengthTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	const FAudioBuffer Default;
	TestEqual(TEXT("Default constructed buffer is empty"), Default.GetView().Num(), 0);
	AllReadsAgreeWithView(*this, TEXT("Default constructed"), Default);

	FAudioBuffer Buffer(Settings);
	AllReadsAgreeWithView(*this, TEXT("Freshly constructed"), Buffer);

	// Writing must not change the length, and the write view must be a whole block long.
	const TArrayView<float> WriteView = Buffer.GetOrCreateView();
	TestEqual(TEXT("Write view is a block long"), WriteView.Num(), NumFrames);
	for (int32 Index = 0; Index < WriteView.Num(); ++Index)
	{
		WriteView[Index] = static_cast<float>(Index + 1);
	}
	AllReadsAgreeWithView(*this, TEXT("After a full write"), Buffer);
	TestEqual(TEXT("The write is visible through GetView()"), CountNonZero(Buffer.GetView()), NumFrames);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Audio::FAlignedFloatBuffer& AsMutableContainer = Buffer;
	const TArrayView<float> AsMutableView = Buffer;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("Mutable FAlignedFloatBuffer conversion is a block long"), AsMutableContainer.Num(), NumFrames);
	TestEqual(TEXT("Mutable TArrayView conversion is a block long"), AsMutableView.Num(), NumFrames);

	// Zero() clears samples, never the length.
	Buffer.Zero();
	AllReadsAgreeWithView(*this, TEXT("After Zero()"), Buffer);
	TestEqual(TEXT("Zero() clears every sample"), CountNonZero(Buffer.GetView()), 0);

	// FAudioBuffer is a registered data type and stays copyable, and nodes do copy whole buffers, so both copy paths
	// have to carry the invariant with them.
	FAudioBuffer Source(Settings);
	Source.GetOrCreateView()[0] = 1.f;

	const FAudioBuffer Copied(Source);
	TestEqual(TEXT("Copy construction preserves the length"), Copied.GetView().Num(), NumFrames);
	AllReadsAgreeWithView(*this, TEXT("Copy constructed"), Copied);

	FAudioBuffer Assigned(Settings);
	Assigned = Source;
	TestEqual(TEXT("Copy assignment preserves the length"), Assigned.GetView().Num(), NumFrames);
	AllReadsAgreeWithView(*this, TEXT("Copy assigned"), Assigned);

	return true;
}

// A table-backed buffer keeps its samples in a row, so until something writes it holds none of its own. Every read
// still sees a block of silence, and the legacy accessors still see a block-long container.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferUnwrittenTableBufferHoldsNothingTest, "Audio.Metasound.DataTypes.AudioBuffer.UnwrittenTableBufferHoldsNothing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferUnwrittenTableBufferHoldsNothingTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FScopedCVar<int32> UseTable(TEXT("au.AudioBuffer.UseTable"), 1);

	FOperatorSettings Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();
	const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(8, NumFrames);
	Settings.SetAudioBufferTable(Table.Get());

	const FAudioBuffer First(Settings);
	const FAudioBuffer Second(Settings);
	UTEST_TRUE("The buffers are table-backed", First.IsTableBacked() && Second.IsTableBacked());

	TestEqual(TEXT("An unwritten buffer reads a block"), First.GetView().Num(), NumFrames);
	TestEqual(TEXT("An unwritten buffer reads as silence"), CountNonZero(First.GetView()), 0);
	TestTrue(TEXT("Unwritten buffers share one silence instead of holding their own"), First.GetView().GetData() == Second.GetView().GetData());
	TestEqual(TEXT("Nothing is resident until a write"), Table.Get()->GetNumResidentRows(), 0);

	FAudioBuffer Written(Settings);
	const TArrayView<float> WriteView = Written.GetOrCreateView();
	UTEST_EQUAL("The write view is a block long", WriteView.Num(), NumFrames);
	WriteView[0] = 1.f;
	TestEqual(TEXT("The write is visible"), CountNonZero(Written.GetView()), 1);
	TestTrue(TEXT("A written buffer reads its own row, not the silence"), Written.GetView().GetData() != First.GetView().GetData());

	const FAudioBuffer LegacyRead(Settings);
	AllReadsAgreeWithView(*this, TEXT("Unwritten table-backed"), LegacyRead);

	return true;
}

// Usual blocks share a small silence. A graph running longer blocks still reads a full block of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferLongBlockReadsFullSilenceTest, "Audio.Metasound.DataTypes.AudioBuffer.LongBlockReadsFullSilence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferLongBlockReadsFullSilenceTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FScopedCVar<int32> UseTable(TEXT("au.AudioBuffer.UseTable"), 1);

	for (const int32 NumFrames : { 256, 4096 })
	{
		FOperatorSettings Settings(48000.f, 48000.f / NumFrames);
		const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock());
		Settings.SetAudioBufferTable(Table.Get());

		const FAudioBuffer Unwritten(Settings);
		UTEST_TRUE(*FString::Printf(TEXT("%d-frame block: the buffer is table-backed, so it reads the shared silence"), NumFrames), Unwritten.IsTableBacked());
		const TArrayView<const float> View = Unwritten.GetViewOrSilence();
		TestEqual(*FString::Printf(TEXT("%d-frame block: silence is a block long"), NumFrames), View.Num(), Settings.GetNumFramesPerBlock());
		TestEqual(*FString::Printf(TEXT("%d-frame block: silence is zeros"), NumFrames), CountNonZero(View), 0);
	}

#if ENABLE_LOW_LEVEL_MEM_TRACKER
	// Its own tag, so the once-per-process silence doesn't count against per-generator memory.
	if (FLowLevelMemTracker::IsEnabled())
	{
		FLowLevelMemTracker& Tracker = FLowLevelMemTracker::Get();
		Tracker.UpdateStatsPerFrame();
		TestTrue(TEXT("The silence is under Audio/MetaSound/Silence"), Tracker.GetTagAmountForTracker(ELLMTracker::Default, FName(TEXT("Audio/MetaSound/Silence")), ELLMTagSet::None) > 0);
	}
#endif // ENABLE_LOW_LEVEL_MEM_TRACKER

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
