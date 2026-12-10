// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeTestHelpers.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"
#include "TypeFamily/ChannelTypeFamily.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::CatPointSource
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		const FName Ambi3Format = TEXT("Cat:AmbisonicsOrder3");
		const FName Surround714Format = TEXT("Cat:Surround7Dot1Dot4");
		const FName SourceOutput = TEXT("Source");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 4;

		// An absent channel is silence.
		float SampleOf(const TArrayView<const float> InView, const int32 InIndex)
		{
			return InView.IsEmpty() ? 0.f : InView[InIndex];
		}

		// Checks each output against Gain * source, for every sample of every block.
		void CheckGains(FAutomationTestBase& InTest, FMetasoundGenerator& InGenerator, const TArray<FName>& InOutputs, TConstArrayView<float> InGains, const float InTolerance)
		{
			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize);

			TArray<float> WorstError;
			WorstError.SetNumZeroed(InOutputs.Num());
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				InGenerator.OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
				const TArrayView<const float> Source = ReadOutput(InGenerator, SourceOutput);
				for (int32 i = 0; i < InOutputs.Num(); ++i)
				{
					const TArrayView<const float> Channel = ReadOutput(InGenerator, InOutputs[i]);
					for (int32 n = 0; n < Source.Num(); ++n)
					{
						WorstError[i] = FMath::Max(WorstError[i], FMath::Abs(SampleOf(Channel, n) - InGains[i] * Source[n]));
					}
				}
			}

			for (int32 i = 0; i < InOutputs.Num(); ++i)
			{
				InTest.TestTrue(FString::Printf(TEXT("%s is gain %f times the source (worst error %g)"), *InOutputs[i].ToString(), InGains[i], WorstError[i]),
					WorstError[i] < InTolerance);
			}
		}

		// Point Source ships in MetasoundExperimental, so skip when it's off. CAT itself always registers, so a missing format
		// is a failure.
		bool CanRun(FAutomationTestBase& InTest)
		{
			const Frontend::FNodeClassRegistryKey PointSourceKey(EMetasoundFrontendClassType::External, PointSource, 1, 0);
			if (!Frontend::INodeClassRegistry::Get()->IsNodeRegistered(PointSourceKey))
			{
				InTest.AddInfo(TEXT("Point Source is not registered, so MetasoundExperimental is off. Nothing to check."));
				return false;
			}

			Audio::IChannelTypeRegistry& Registry = Audio::GetChannelRegistry();
			if (!Registry.FindConcreteChannel(TEXT("Cat:Stereo2Dot0")))
			{
				InTest.AddError(TEXT("CAT schemas are not registered."));
				return false;
			}
			if (!Registry.FindConcreteChannel(Ambi3Format) || !Registry.FindConcreteChannel(Surround714Format))
			{
				InTest.AddError(TEXT("CAT is registered but the Ambi3 or 7.1.4 format is missing."));
				return false;
			}
			return true;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatPointSourceEncodesAmbiXTest,
		"Audio.Metasound.Cat.PointSource.EncodesAmbiX",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatPointSourceEncodesAmbiXTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		const FVector2f Directions[] = { { 30.f, 0.f }, { -110.f, 35.f }, { 160.f, -20.f } };
		for (const FVector2f& Direction : Directions)
		{
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Source = AddPointSource(*this, Builder, Ambi3Format, Direction.X, Direction.Y);
			UTEST_TRUE("Sine -> Point Source", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Source, TEXT("Input")));
			Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), SourceOutput);

			TArray<FName> Outputs;
			UTEST_TRUE("Break Ambi3", AddBreakOutputs(*this, Builder, Source, Ambi3Format, TEXT(""), Outputs));

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			UTEST_NOT_NULL("Built the generator", Generator.Get());

			TArray<float> Expected;
			Expected.SetNumUninitialized(Outputs.Num());
			FSphericalHarmonicCalculator::ComputeAmbiXChannelGains(3, FMath::DegreesToRadians(-Direction.X), FMath::DegreesToRadians(Direction.Y), Expected);

			// First order written out, so CAT's + right azimuth reaching AmbiX's + left Y is checked without the calculator.
			const float AzimuthLeft = FMath::DegreesToRadians(-Direction.X);
			const float Elevation = FMath::DegreesToRadians(Direction.Y);
			UTEST_EQUAL_TOLERANCE("W", Expected[0], 1.f, 1e-5f);
			UTEST_EQUAL_TOLERANCE("Y", Expected[1], FMath::Cos(Elevation) * FMath::Sin(AzimuthLeft), 1e-5f);
			UTEST_EQUAL_TOLERANCE("Z", Expected[2], FMath::Sin(Elevation), 1e-5f);
			UTEST_EQUAL_TOLERANCE("X", Expected[3], FMath::Cos(Elevation) * FMath::Cos(AzimuthLeft), 1e-5f);

			AddInfo(FString::Printf(TEXT("Direction (%g, %g)"), Direction.X, Direction.Y));
			CheckGains(*this, *Generator, Outputs, Expected, 1e-4f);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatPointSourceMatchesEncodeThenCastTest,
		"Audio.Metasound.Cat.PointSource.DiscreteMatchesEncodeThenCast",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatPointSourceMatchesEncodeThenCastTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		constexpr float Azimuth = -70.f;
		constexpr float Elevation = 25.f;

		// Sine -> Point Source (7.1.4) -> Break, and Sine -> Point Source (Ambi3) -> Cast (7.1.4) -> Break.
		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), SourceOutput);

		const Frontend::FNodeHandle Direct = AddPointSource(*this, Builder, Surround714Format, Azimuth, Elevation);
		const Frontend::FNodeHandle Encoded = AddPointSource(*this, Builder, Ambi3Format, Azimuth, Elevation);
		const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
		UTEST_TRUE("Configure Cast", Cast->IsValid() && ConfigureNode(*this, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), Surround714Format); }));
		UTEST_TRUE("Sine -> direct", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Direct, TEXT("Input")));
		UTEST_TRUE("Sine -> encoded", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Encoded, TEXT("Input")));
		UTEST_TRUE("Encoded -> Cast", FNodeTestGraphBuilder::ConnectNodes(Encoded, TEXT("Output"), Cast, TEXT("Input")));

		TArray<FName> DirectOutputs;
		TArray<FName> CastOutputs;
		UTEST_TRUE("Break direct", AddBreakOutputs(*this, Builder, Direct, Surround714Format, TEXT("Direct "), DirectOutputs));
		UTEST_TRUE("Break cast", AddBreakOutputs(*this, Builder, Cast, Surround714Format, TEXT("Cast "), CastOutputs));

		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(BlockSize);
		float WorstError = 0.f;
		float Loudest = 0.f;
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
			for (int32 i = 0; i < DirectOutputs.Num(); ++i)
			{
				const TArrayView<const float> DirectChannel = ReadOutput(*Generator, DirectOutputs[i]);
				const TArrayView<const float> CastChannel = ReadOutput(*Generator, CastOutputs[i]);
				for (int32 n = 0; n < BlockSize; ++n)
				{
					WorstError = FMath::Max(WorstError, FMath::Abs(SampleOf(DirectChannel, n) - SampleOf(CastChannel, n)));
					Loudest = FMath::Max(Loudest, FMath::Abs(SampleOf(DirectChannel, n)));
				}
			}
		}

		UTEST_TRUE(FString::Printf(TEXT("The direct output carries signal (peak %f)"), Loudest), Loudest > 0.1f);
		UTEST_TRUE(FString::Printf(TEXT("Direct 7.1.4 matches Ambi3 cast to 7.1.4 (worst error %g)"), WorstError), WorstError < 1e-4f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatPointSourceAtSpeakerTest,
		"Audio.Metasound.Cat.PointSource.AtSpeakerPlaysOnlyThatSpeaker",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatPointSourceAtSpeakerTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		// Third order resolves every 7.1.4 speaker, so a source at one decodes to that speaker alone.
		const Audio::FDiscreteChannelTypeFamily* Layout = Audio::GetChannelRegistry().FindConcreteChannel(Surround714Format)->Cast<Audio::FDiscreteChannelTypeFamily>();
		UTEST_NOT_NULL("7.1.4 is a discrete layout", Layout);
		const TArray<Audio::FDiscreteChannelTypeFamily::FSpeaker>& Speakers = Layout->GetSpeakerOrder();
		const int32 Target = Speakers.IndexOfByPredicate([](const Audio::FDiscreteChannelTypeFamily::FSpeaker& InSpeaker) { return InSpeaker.ID == TEXT("TFL"); });
		UTEST_NOT_EQUAL("7.1.4 has a TFL speaker", Target, static_cast<int32>(INDEX_NONE));

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		const Frontend::FNodeHandle Source = AddPointSource(*this, Builder, Surround714Format, Speakers[Target].AzimuthDegrees, Speakers[Target].ElevationDegrees);
		UTEST_TRUE("Sine -> Point Source", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Source, TEXT("Input")));
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), SourceOutput);

		TArray<FName> Outputs;
		UTEST_TRUE("Break 7.1.4", AddBreakOutputs(*this, Builder, Source, Surround714Format, TEXT(""), Outputs));

		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());

		TArray<float> Expected;
		Expected.SetNumZeroed(Outputs.Num());
		Expected[Target] = 1.f;
		CheckGains(*this, *Generator, Outputs, Expected, 1e-3f);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
