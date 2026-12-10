// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "Containers/Array.h"
#include "DSP/AudioBufferLifetime.h"
#include "Misc/AutomationTest.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::Cat::CompositeTranscode
{
	// No registered format is a composite yet, so the test builds one from two registered discrete formats.
	class FTestComposite final : public Audio::FCompositeChannelTypeFamily
	{
	public:
		FTestComposite(Audio::FChannelTypeFamily* InParent, TArray<FContainedType>&& InTypes)
			: FCompositeChannelTypeFamily(TEXT("Test:CompositeTranscode"), InParent, TEXT("Test Composite"), false, false)
		{
			Types = MoveTemp(InTypes);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatCompositeTranscodesEveryTypeTest,
		"Audio.Metasound.Cat.CompositeTranscodesEveryContainedFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatCompositeTranscodesEveryTypeTest::RunTest(const FString&)
	{
		using namespace Audio;
		using namespace Audio::ChannelAgnosticTranscoder;

		const FName StereoName = TEXT("Cat:Stereo2Dot0");
		const FChannelTypeFamily* Stereo = GetChannelRegistry().FindChannel(StereoName);
		FChannelTypeFamily* DiscreteParent = GetChannelRegistry().FindChannel(TEXT("Cat:Discrete"));
		UTEST_NOT_NULL("Stereo is registered", Stereo);
		UTEST_NOT_NULL("The discrete base is registered", DiscreteParent);

		// Two stereo beds side by side, so each contained transcode is a pass through into the same two channels.
		const FTestComposite Composite(DiscreteParent, { { StereoName, 0, 2 }, { StereoName, 2, 2 } });
		const FTranscoder Transcoder = FTranscoderResolver::Resolve(Composite, FGetTranscoderParams{ .ToType = *Stereo, .TranscodeMethod = EChannelTranscodeMethod::MixUpOrDown });
		UTEST_TRUE("Composite to stereo resolves", static_cast<bool>(Transcoder));

		constexpr int32 NumFrames = 64;
		FAudioBufferTable Table(16, NumFrames, TEXT("CompositeTranscode"));

		const float SourceValues[] = { 1.0f, 2.0f, 10.0f, 20.0f };
		TArray<FAudioBufferHandle> Source;
		TArray<FAudioBufferHandle> Destination;
		for (const float Value : SourceValues)
		{
			// No predicted readers, so nothing may claim these rows: the transcode must not leave a reader behind on them.
			FAudioBufferHandle& Handle = Source.Emplace_GetRef(Table.CreateHandle(0));
			for (float& Sample : Table.GetOrCreateView(Handle))
			{
				Sample = Value;
			}
		}
		for (int32 Channel = 0; Channel < 2; ++Channel)
		{
			Destination.Emplace(Table.CreateHandle(1));
		}

		// Taken after both arrays are full, so growing them can't move a handle out from under its pointer.
		TArray<const FAudioBufferHandle*> SourcePointers;
		TArray<FAudioBufferHandle*> DestinationPointers;
		for (const FAudioBufferHandle& Handle : Source)
		{
			SourcePointers.Add(&Handle);
		}
		for (FAudioBufferHandle& Handle : Destination)
		{
			DestinationPointers.Add(&Handle);
		}

		Transcoder({ SourcePointers, DestinationPointers, Table, NumFrames });

		// Each output channel is the sum of the two beds. Keeping only the last coder gives 10 and 20.
		const float Expected[] = { 11.0f, 22.0f };
		for (int32 Channel = 0; Channel < 2; ++Channel)
		{
			const TArrayView<const float> Output = Table.GetView(Destination[Channel]);
			UTEST_EQUAL(FString::Printf(TEXT("Channel %d has a full block"), Channel), Output.Num(), NumFrames);
			UTEST_EQUAL(FString::Printf(TEXT("Channel %d sums both beds"), Channel), Output[0], Expected[Channel]);
			UTEST_EQUAL(FString::Printf(TEXT("Channel %d sums both beds on its last frame"), Channel), Output[NumFrames - 1], Expected[Channel]);
		}

		// The first bed is forwarded into the destination, so the sum has to land in a copy, not in the source row.
		for (int32 Channel = 0; Channel < Source.Num(); ++Channel)
		{
			UTEST_EQUAL(FString::Printf(TEXT("Source channel %d is unchanged"), Channel), Table.GetView(Source[Channel])[0], SourceValues[Channel]);
			UTEST_FALSE(FString::Printf(TEXT("Source channel %d is still not claimable"), Channel), Table.CanClaim(Source[Channel]));
		}
		return true;
	}
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
