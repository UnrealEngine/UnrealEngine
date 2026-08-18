// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Containers/ArrayView.h"
#include "DSP/AlignedBuffer.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundOperatorSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// FAudioBuffer's two invariants, pinned. Call sites pair a view pointer with the stored Num(), so if a read ever
// yields fewer samples than Num() claims, hundreds of loops run off the end. Sparse buffers are about to make
// "never written" a real state, and these are what stop it becoming an empty view.
//////////////////////////////////////////////////////////////////////////

namespace MetasoundAudioBufferTestsPrivate
{
	using namespace Metasound;

	// Every way of reading a buffer has to report the same length, including the deprecated conversions.
	void AllReadsAgreeWithNum(FAutomationTestBase& InTest, const FString& InWhat, const FAudioBuffer& InBuffer)
	{
		const int32 Expected = InBuffer.Num();

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const Audio::FAlignedFloatBuffer& AsContainer = InBuffer;
		const TArrayView<const float> AsArrayView = InBuffer;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		InTest.TestEqual(InWhat + TEXT(": GetView()"), InBuffer.GetView().Num(), Expected);
		InTest.TestEqual(InWhat + TEXT(": FAlignedFloatBuffer conversion"), AsContainer.Num(), Expected);
		InTest.TestEqual(InWhat + TEXT(": TArrayView conversion"), AsArrayView.Num(), Expected);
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

// A buffer nobody has written reads as Num() zeros. Under sparse buffers there is no allocation to read from, so this
// is the case that has to synthesise one rather than return an empty view.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferReadsAsZerosTest, "Audio.Metasound.DataTypes.AudioBuffer.ReadsAsZerosBeforeWrite", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferReadsAsZerosTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	const FAudioBuffer FromSettings(Settings);
	TestEqual(TEXT("Settings constructor reports the block size"), FromSettings.Num(), NumFrames);
	TestEqual(TEXT("An unwritten buffer reads Num() samples, not zero of them"), FromSettings.GetView().Num(), NumFrames);
	TestEqual(TEXT("An unwritten buffer reads as silence"), CountNonZero(FromSettings.GetView()), 0);

	const FAudioBuffer FromCount(NumFrames);
	TestEqual(TEXT("Explicit count constructor reports that count"), FromCount.Num(), NumFrames);
	TestEqual(TEXT("Explicit count buffer reads Num() samples"), FromCount.GetView().Num(), NumFrames);
	TestEqual(TEXT("Explicit count buffer reads as silence"), CountNonZero(FromCount.GetView()), 0);

	return true;
}

// Num() is stored rather than derived, so it can now drift from the memory behind it. Nothing else in the suite
// checks that it doesn't.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAudioBufferNumMatchesViewTest, "Audio.Metasound.DataTypes.AudioBuffer.NumMatchesViewLength", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAudioBufferNumMatchesViewTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundAudioBufferTestsPrivate;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	const FAudioBuffer Default;
	TestEqual(TEXT("Default constructed buffer is empty"), Default.Num(), 0);
	AllReadsAgreeWithNum(*this, TEXT("Default constructed"), Default);

	FAudioBuffer Buffer(Settings);
	AllReadsAgreeWithNum(*this, TEXT("Freshly constructed"), Buffer);

	// Writing must not change the length, and the write view must be as long as Num() claims.
	const TArrayView<float> WriteView = Buffer.GetOrCreateView();
	TestEqual(TEXT("Write view is Num() long"), WriteView.Num(), NumFrames);
	for (int32 Index = 0; Index < WriteView.Num(); ++Index)
	{
		WriteView[Index] = static_cast<float>(Index + 1);
	}
	AllReadsAgreeWithNum(*this, TEXT("After a full write"), Buffer);
	TestEqual(TEXT("The write is visible through GetView()"), CountNonZero(Buffer.GetView()), NumFrames);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Audio::FAlignedFloatBuffer& AsMutableContainer = Buffer;
	const TArrayView<float> AsMutableView = Buffer;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("Mutable FAlignedFloatBuffer conversion is Num() long"), AsMutableContainer.Num(), NumFrames);
	TestEqual(TEXT("Mutable TArrayView conversion is Num() long"), AsMutableView.Num(), NumFrames);

	// Zero() clears samples, never the length.
	Buffer.Zero();
	AllReadsAgreeWithNum(*this, TEXT("After Zero()"), Buffer);
	TestEqual(TEXT("Zero() clears every sample"), CountNonZero(Buffer.GetView()), 0);

	// FAudioBuffer is a registered data type and stays copyable, and nodes do copy whole buffers, so both copy paths
	// have to carry the invariant with them.
	FAudioBuffer Source(Settings);
	Source.GetOrCreateView()[0] = 1.f;

	const FAudioBuffer Copied(Source);
	TestEqual(TEXT("Copy construction preserves Num()"), Copied.Num(), NumFrames);
	AllReadsAgreeWithNum(*this, TEXT("Copy constructed"), Copied);

	FAudioBuffer Assigned(Settings);
	Assigned = Source;
	TestEqual(TEXT("Copy assignment preserves Num()"), Assigned.Num(), NumFrames);
	AllReadsAgreeWithNum(*this, TEXT("Copy assigned"), Assigned);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
