// Copyright Epic Games, Inc. All Rights Reserved.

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
		const FNodeClassName SineAudio { StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant };
		const FNodeClassName PointSource { TEXT("Experimental"), TEXT("CatPointSource"), NAME_None };
		const FNodeClassName CatCast { TEXT("Experimental"), TEXT("CatCastingOperator"), NAME_None };
		const FNodeClassName CatBreak { TEXT("Experimental"), TEXT("CatBreakOperator"), NAME_None };

		const FName Ambi3Format = TEXT("Cat:AmbisonicsOrder3");
		const FName Atmos714Format = TEXT("Cat:Atmos7Dot1Dot4");
		const FName SourceOutput = TEXT("Source");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 4;

		// The experimental node configs are private to their module, hence reflection.
		bool ConfigureNode(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, TFunctionRef<bool(const UScriptStruct&, void*)> InEdit)
		{
			using namespace Frontend;

			const FNodeClassRegistryKey Key { InNode->GetClassMetadata() };
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Config = INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(Key);
			if (!Config.IsValid() || !InEdit(*Config.GetScriptStruct(), Config.GetMutableMemory()))
			{
				InTest.AddError(FString::Printf(TEXT("Could not configure %s."), *Key.ToString()));
				return false;
			}
			InNode->SetNodeConfiguration(MoveTemp(Config));
			return true;
		}

		bool SetName(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const FName InValue)
		{
			const FNameProperty* Property = FindFProperty<FNameProperty>(&InStruct, InProperty);
			if (Property)
			{
				Property->SetPropertyValue_InContainer(InMemory, InValue);
			}
			return Property != nullptr;
		}

		bool SetInt(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const int32 InValue)
		{
			const FIntProperty* Property = FindFProperty<FIntProperty>(&InStruct, InProperty);
			if (Property)
			{
				Property->SetPropertyValue_InContainer(InMemory, InValue);
			}
			return Property != nullptr;
		}

		bool SetEnum(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const TCHAR* InValueName)
		{
			const FEnumProperty* Property = FindFProperty<FEnumProperty>(&InStruct, InProperty);
			if (!Property)
			{
				return false;
			}
			const int64 Value = Property->GetEnum()->GetValueByNameString(InValueName);
			if (Value == INDEX_NONE)
			{
				return false;
			}
			Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(InMemory), Value);
			return true;
		}

		bool SetFloatInput(const Frontend::FNodeHandle& InNode, const FName InInput, const float InValue)
		{
			FMetasoundFrontendLiteral Literal;
			Literal.Set(InValue);
			const Frontend::FInputHandle Input = InNode->GetInputWithVertexName(InInput);
			if (!Input->IsValid())
			{
				return false;
			}
			Input->SetLiteral(Literal);
			return true;
		}

		// Point Source at a direction, configured for a format and method. Configured before connecting, since the format
		// decides the output pin's type.
		Frontend::FNodeHandle AddPointSource(FAutomationTestBase& InTest, const FNodeTestGraphBuilder& InBuilder, const FName InFormat, const float InAzimuth, const float InElevation)
		{
			const Frontend::FNodeHandle Node = InBuilder.AddNode(PointSource, 1);
			const bool bConfigured = Node->IsValid() && ConfigureNode(InTest, Node, [InFormat](const UScriptStruct& InStruct, void* InMemory)
				{
					return SetName(InStruct, InMemory, TEXT("ToType"), InFormat)
						&& SetEnum(InStruct, InMemory, TEXT("Method"), TEXT("Ambisonic"))
						&& SetInt(InStruct, InMemory, TEXT("AmbisonicOrder"), 3);
				});
			if (!bConfigured || !SetFloatInput(Node, TEXT("Azimuth"), InAzimuth) || !SetFloatInput(Node, TEXT("Elevation"), InElevation))
			{
				InTest.AddError(TEXT("Could not set up Point Source."));
			}
			return Node;
		}

		// Break with one side-data output per channel, named Prefix + the pin name.
		bool AddBreakOutputs(FAutomationTestBase& InTest, FNodeTestGraphBuilder& InBuilder, const Frontend::FNodeHandle& InCatSource, const FName InFormat, const FString& InPrefix, TArray<FName>& OutOutputs)
		{
			const Audio::FChannelTypeFamily* Format = Audio::GetChannelRegistry().FindConcreteChannel(InFormat);
			const Frontend::FNodeHandle Break = InBuilder.AddNode(CatBreak, 1);
			if (!Format || !Break->IsValid()
				|| !ConfigureNode(InTest, Break, [InFormat](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("Format"), InFormat); })
				|| !FNodeTestGraphBuilder::ConnectNodes(InCatSource, TEXT("Output"), Break, TEXT("Input")))
			{
				InTest.AddError(FString::Printf(TEXT("Could not break %s."), *InFormat.ToString()));
				return false;
			}

			for (int32 Channel = 0; Channel < Format->NumChannels(); ++Channel)
			{
				const FName Pin = Format->GetChannelName(Channel)->Name;
				const FName Output(InPrefix + Pin.ToString());
				InBuilder.AddAndConnectDataReferenceOutput(Break, Pin, GetMetasoundDataTypeName<FAudioBuffer>(), Output, false);
				OutOutputs.Add(Output);
			}
			return true;
		}

		TArrayView<const float> ReadOutput(FMetasoundGenerator& InGenerator, const FName InOutput)
		{
			const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(InOutput);
			return Buffer.IsSet() ? (*Buffer)->GetView() : TArrayView<const float>();
		}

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
			if (!Registry.FindConcreteChannel(Ambi3Format) || !Registry.FindConcreteChannel(Atmos714Format))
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

		const Frontend::FNodeHandle Direct = AddPointSource(*this, Builder, Atmos714Format, Azimuth, Elevation);
		const Frontend::FNodeHandle Encoded = AddPointSource(*this, Builder, Ambi3Format, Azimuth, Elevation);
		const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
		UTEST_TRUE("Configure Cast", Cast->IsValid() && ConfigureNode(*this, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), Atmos714Format); }));
		UTEST_TRUE("Sine -> direct", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Direct, TEXT("Input")));
		UTEST_TRUE("Sine -> encoded", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Encoded, TEXT("Input")));
		UTEST_TRUE("Encoded -> Cast", FNodeTestGraphBuilder::ConnectNodes(Encoded, TEXT("Output"), Cast, TEXT("Input")));

		TArray<FName> DirectOutputs;
		TArray<FName> CastOutputs;
		UTEST_TRUE("Break direct", AddBreakOutputs(*this, Builder, Direct, Atmos714Format, TEXT("Direct "), DirectOutputs));
		UTEST_TRUE("Break cast", AddBreakOutputs(*this, Builder, Cast, Atmos714Format, TEXT("Cast "), CastOutputs));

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
		const Audio::FDiscreteChannelTypeFamily* Layout = Audio::GetChannelRegistry().FindConcreteChannel(Atmos714Format)->Cast<Audio::FDiscreteChannelTypeFamily>();
		UTEST_NOT_NULL("7.1.4 is a discrete layout", Layout);
		const TArray<Audio::FDiscreteChannelTypeFamily::FSpeaker>& Speakers = Layout->GetSpeakerOrder();
		const int32 Target = Speakers.IndexOfByPredicate([](const Audio::FDiscreteChannelTypeFamily::FSpeaker& InSpeaker) { return InSpeaker.ID == TEXT("TFL"); });
		UTEST_NOT_EQUAL("7.1.4 has a TFL speaker", Target, static_cast<int32>(INDEX_NONE));

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		const Frontend::FNodeHandle Source = AddPointSource(*this, Builder, Atmos714Format, Speakers[Target].AzimuthDegrees, Speakers[Target].ElevationDegrees);
		UTEST_TRUE("Sine -> Point Source", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Source, TEXT("Input")));
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), SourceOutput);

		TArray<FName> Outputs;
		UTEST_TRUE("Break 7.1.4", AddBreakOutputs(*this, Builder, Source, Atmos714Format, TEXT(""), Outputs));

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
