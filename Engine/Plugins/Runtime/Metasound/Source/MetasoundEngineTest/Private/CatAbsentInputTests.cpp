// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "CatNodeTestHelpers.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "NodeTestGraphBuilder.h"
#include "TypeFamily/ChannelTypeFamily.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::CatAbsentInputs
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		const FName Ambi3Format = TEXT("Cat:AmbisonicsOrder3");
		const FName Surround714Format = TEXT("Cat:Surround7Dot1Dot4");
		const FName StereoFormat = TEXT("Cat:Stereo2Dot0");
		const FNodeClassName CatMixer { TEXT("CatAudioMixer"), TEXT("CAT Mixer Node"), NAME_None };

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 4;

		bool CanRun(FAutomationTestBase& InTest)
		{
			const Frontend::FNodeClassRegistryKey PointSourceKey(EMetasoundFrontendClassType::External, PointSource, 1, 0);
			if (!Frontend::INodeClassRegistry::Get()->IsNodeRegistered(PointSourceKey))
			{
				InTest.AddInfo(TEXT("Point Source is not registered, so MetasoundExperimental is off. Nothing to check."));
				return false;
			}
			return true;
		}

		// Sine -> Gain -> Point Source (Ambi3) -> Cast (7.1.4) -> Break, so both nodes sit on the path every output reads. The sine
		// is also the one audio output, without which the generator renders nothing.
		TUniquePtr<FMetasoundGenerator> BuildSourceThenCast(FAutomationTestBase& InTest, TArray<FName>& OutOutputs)
		{
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Gain = AbsentInputs::AddDrivableGain(Builder, "DriveGain");
			const Frontend::FNodeHandle Source = AddPointSource(InTest, Builder, Ambi3Format, -70.f, 25.f);
			const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
			if (!Gain->IsValid() || !Cast->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Gain, TEXT("PrimaryOperand"))
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, TEXT("Out"), Source, TEXT("Input"))
				|| !ConfigureNode(InTest, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), Surround714Format); })
				|| !FNodeTestGraphBuilder::ConnectNodes(Source, TEXT("Output"), Cast, TEXT("Input"))
				|| !AddBreakOutputs(InTest, Builder, Cast, Surround714Format, TEXT(""), OutOutputs))
			{
				InTest.AddError(TEXT("Could not set up Sine -> Gain -> Point Source -> Cast."));
				return nullptr;
			}
			Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), "Source");

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (Generator.IsValid())
			{
				Generator->SetInputValue<float>("DriveGain", 1.0f);
			}
			return Generator;
		}

		// Every output of every block, an absent channel as zeros.
		TArray<float> Render(FAutomationTestBase& InTest, const int32 InUseTable)
		{
			// Before the generator is built: the lever is read once at graph build.
			const EngineTest::FScopedBufferTableLever Lever(InUseTable);
			TArray<FName> Outputs;
			const TUniquePtr<FMetasoundGenerator> Generator = BuildSourceThenCast(InTest, Outputs);
			TArray<float> Rendered;
			if (!Generator.IsValid())
			{
				return Rendered;
			}

			// Without this a missing lever would render both runs in one mode and compare a render with itself. The generator
			// owns a table either way; the lever decides whether buffers are delivered onto it.
			const TOptional<TDataReadReference<FAudioBuffer>> FirstOutput = Outputs.IsEmpty() ? TOptional<TDataReadReference<FAudioBuffer>>() : Generator->GetOutputReadReference<FAudioBuffer>(Outputs[0]);
			if (!Lever.IsValid() || !FirstOutput.IsSet() || (*FirstOutput)->IsTableBacked() != (InUseTable != 0))
			{
				InTest.AddError(FString::Printf(TEXT("The render asked for UseTable=%d and did not get it."), InUseTable));
				return Rendered;
			}

			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize);
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
				for (const FName& Output : Outputs)
				{
					const TArrayView<const float> Channel = ReadOutput(*Generator, Output);
					for (int32 n = 0; n < BlockSize; ++n)
					{
						Rendered.Add(Channel.IsEmpty() ? 0.f : Channel[n]);
					}
				}
			}
			return Rendered;
		}

		bool AnyOutputPresent(FMetasoundGenerator& InGenerator, const TArray<FName>& InOutputs)
		{
			for (const FName& Output : InOutputs)
			{
				const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(Output);
				if (Buffer.IsSet() && !(*Buffer)->IsAbsent())
				{
					return true;
				}
			}
			return false;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatAbsentInputsPresentMatchesTableOffTest,
		"Audio.Metasound.Cat.AbsentInputs.PresentInputMatchesTableOff",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatAbsentInputsPresentMatchesTableOffTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		const TArray<float> WithoutTable = Render(*this, 0);
		const TArray<float> WithTable = Render(*this, 1);
		UTEST_TRUE("Rendered both", !WithoutTable.IsEmpty() && WithoutTable.Num() == WithTable.Num());

		float Loudest = 0.f;
		int32 FirstMismatch = INDEX_NONE;
		for (int32 Index = 0; Index < WithTable.Num(); ++Index)
		{
			Loudest = FMath::Max(Loudest, FMath::Abs(WithoutTable[Index]));
			if (FirstMismatch == INDEX_NONE && WithTable[Index] != WithoutTable[Index])
			{
				FirstMismatch = Index;
			}
		}

		UTEST_TRUE(FString::Printf(TEXT("The output carries signal (peak %f)"), Loudest), Loudest > 0.1f);
		UTEST_EQUAL("A present input renders bit-identical to table-off (first mismatch)", FirstMismatch, static_cast<int32>(INDEX_NONE));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatAbsentInputsLeaveOutputAbsentTest,
		"Audio.Metasound.Cat.AbsentInputs.AbsentInputLeavesOutputAbsent",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatAbsentInputsLeaveOutputAbsentTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		TArray<FName> Outputs;
		const TUniquePtr<FMetasoundGenerator> Generator = BuildSourceThenCast(*this, Outputs);
		UTEST_NOT_NULL("Built the generator", Generator.Get());

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}
		UTEST_TRUE("Driven, the chain writes its outputs", AnyOutputPresent(*Generator, Outputs));

		// The first block after the cut fades out; the gain releases its output from the next one.
		Generator->SetInputValue<float>("DriveGain", 0.0f);
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}

		for (const FName& Output : Outputs)
		{
			const TOptional<TDataReadReference<FAudioBuffer>> Buffer = Generator->GetOutputReadReference<FAudioBuffer>(Output);
			UTEST_TRUE(FString::Printf(TEXT("%s is absent"), *Output.ToString()), Buffer.IsSet() && (*Buffer)->IsAbsent());
		}
		return true;
	}
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatAbsentInputsNeverWrittenTest,
		"Audio.Metasound.Cat.AbsentInputs.NeverWrittenInputLeavesOutputAbsent",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatAbsentInputsNeverWrittenTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		// A never-written input reads as a silence block, not an empty one, so only IsAbsent tells Point Source to stay
		// released. The sine is the audio output that makes the graph render.
		FNodeTestGraphBuilder Builder;
		const FName AudioType = GetMetasoundDataTypeName<FAudioBuffer>();
		const Frontend::FNodeHandle Silent = Builder.AddInput("Silent", AudioType);
		const Frontend::FNodeHandle Source = AddPointSource(*this, Builder, Ambi3Format, -70.f, 25.f);
		const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
		TArray<FName> Outputs;
		UTEST_TRUE("Wire Silent -> Point Source -> Cast -> Break", Cast->IsValid()
			&& FNodeTestGraphBuilder::ConnectNodes(Silent, TEXT("Silent"), Source, TEXT("Input"))
			&& ConfigureNode(*this, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), Surround714Format); })
			&& FNodeTestGraphBuilder::ConnectNodes(Source, TEXT("Output"), Cast, TEXT("Input"))
			&& AddBreakOutputs(*this, Builder, Cast, Surround714Format, TEXT(""), Outputs));
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), AudioType, "Source");

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());
		const TOptional<TDataReadReference<FAudioBuffer>> FirstOutput = Outputs.IsEmpty() ? TOptional<TDataReadReference<FAudioBuffer>>() : Generator->GetOutputReadReference<FAudioBuffer>(Outputs[0]);
		UTEST_TRUE("The outputs are delivered onto the table", FirstOutput.IsSet() && (*FirstOutput)->IsTableBacked());

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}
		UTEST_TRUE("The graph rendered", Interleaved.ContainsByPredicate([](const float InSample) { return InSample != 0.f; }));

		UTEST_FALSE("No output is written", AnyOutputPresent(*Generator, Outputs));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatMixerMixedFormatsDoNotCloneTest,
		"Audio.Metasound.Cat.Mixer.MixedFormatsDoNotClone",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatMixerMixedFormatsDoNotCloneTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		// A stereo input the mixer's transcode forwards, then an Ambi3 input it has to write, into one stereo mix.
		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		const Frontend::FNodeHandle Forwarded = AddPointSource(*this, Builder, StereoFormat, 30.f, 0.f);
		const Frontend::FNodeHandle Written = AddPointSource(*this, Builder, Ambi3Format, -70.f, 25.f);
		const Frontend::FNodeHandle Mixer = Builder.AddNode(CatMixer, 1);
		UTEST_TRUE("Configure the mixer", Mixer->IsValid() && ConfigureNode(*this, Mixer, [](const UScriptStruct& InStruct, void* InMemory)
			{
				return SetEnum(InStruct, InMemory, TEXT("FormatChoosingMethod"), TEXT("Custom"))
					&& SetName(InStruct, InMemory, TEXT("CustomMixFormat"), StereoFormat)
					&& SetInt(InStruct, InMemory, TEXT("NumInputs"), 2);
			}));

		FName FirstInput = TEXT("In");
		FirstInput.SetNumber(0);
		FName SecondInput = TEXT("In");
		SecondInput.SetNumber(1);
		UTEST_TRUE("Wire the sources", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Forwarded, TEXT("Input"))
			&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Written, TEXT("Input"))
			&& FNodeTestGraphBuilder::ConnectNodes(Forwarded, TEXT("Output"), Mixer, FirstInput)
			&& FNodeTestGraphBuilder::ConnectNodes(Written, TEXT("Output"), Mixer, SecondInput));
		FName FirstGain = TEXT("Gain");
		FirstGain.SetNumber(0);
		FName SecondGain = TEXT("Gain");
		SecondGain.SetNumber(1);
		UTEST_TRUE("Set the gains", SetFloatInput(Mixer, FirstGain, 1.f) && SetFloatInput(Mixer, SecondGain, 1.f));

		// The mixer's pin is the base CAT type, so a cast pins it to stereo before the Break.
		TArray<FName> Outputs;
		const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
		UTEST_TRUE("Cast and break the mix", Cast->IsValid()
			&& ConfigureNode(*this, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), StereoFormat); })
			&& FNodeTestGraphBuilder::ConnectNodes(Mixer, TEXT("Cat Out"), Cast, TEXT("Input"))
			&& AddBreakOutputs(*this, Builder, Cast, StereoFormat, TEXT(""), Outputs));
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), "Source");

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());
		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
		}

		UTEST_TRUE("The mix carries signal", AnyOutputPresent(*Generator, Outputs));
		UTEST_EQUAL("No row was cloned on write", Table->GetNumClones(), 0);
		return true;
	}
	namespace Private
	{
		// Rows materialized per block, steady state, for two Ambi3 sources mixed to stereo: both transcodes write their own rows.
		int32 RowsPerBlockForWritingMix(FAutomationTestBase& InTest, const float InSecondGain)
		{
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle First = AddPointSource(InTest, Builder, Ambi3Format, 30.f, 0.f);
			const Frontend::FNodeHandle Second = AddPointSource(InTest, Builder, Ambi3Format, -70.f, 25.f);
			const Frontend::FNodeHandle Mixer = Builder.AddNode(CatMixer, 1);
			const Frontend::FNodeHandle Cast = Builder.AddNode(CatCast, 1);
			FName FirstInput = TEXT("In");
			FirstInput.SetNumber(0);
			FName SecondInput = TEXT("In");
			SecondInput.SetNumber(1);
			FName FirstGain = TEXT("Gain");
			FirstGain.SetNumber(0);
			FName SecondGain = TEXT("Gain");
			SecondGain.SetNumber(1);
			TArray<FName> Outputs;
			const bool bWired = Mixer->IsValid() && Cast->IsValid()
				&& ConfigureNode(InTest, Mixer, [](const UScriptStruct& InStruct, void* InMemory)
					{
						return SetEnum(InStruct, InMemory, TEXT("FormatChoosingMethod"), TEXT("Custom"))
							&& SetName(InStruct, InMemory, TEXT("CustomMixFormat"), StereoFormat)
							&& SetInt(InStruct, InMemory, TEXT("NumInputs"), 2);
					})
				&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), First, TEXT("Input"))
				&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Second, TEXT("Input"))
				&& FNodeTestGraphBuilder::ConnectNodes(First, TEXT("Output"), Mixer, FirstInput)
				&& FNodeTestGraphBuilder::ConnectNodes(Second, TEXT("Output"), Mixer, SecondInput)
				&& SetFloatInput(Mixer, FirstGain, 1.f) && SetFloatInput(Mixer, SecondGain, InSecondGain)
				&& ConfigureNode(InTest, Cast, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("ToType"), StereoFormat); })
				&& FNodeTestGraphBuilder::ConnectNodes(Mixer, TEXT("Cat Out"), Cast, TEXT("Input"))
				&& AddBreakOutputs(InTest, Builder, Cast, StereoFormat, TEXT(""), Outputs);
			Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>(), "Source");
			const TUniquePtr<FMetasoundGenerator> Generator = bWired ? Builder.BuildGenerator(SampleRate, BlockSize) : nullptr;
			const Audio::FAudioBufferTable* Table = Generator.IsValid() ? Generator->GetBufferTable() : nullptr;
			// The generator owns a table either way; counting its rows only means something if buffers are delivered onto it.
			const TOptional<TDataReadReference<FAudioBuffer>> FirstOutput = (Generator.IsValid() && !Outputs.IsEmpty())
				? Generator->GetOutputReadReference<FAudioBuffer>(Outputs[0]) : TOptional<TDataReadReference<FAudioBuffer>>();
			if (!Table || !FirstOutput.IsSet() || !(*FirstOutput)->IsTableBacked())
			{
				InTest.AddError(TEXT("Could not build the writing mix with its buffers on a table."));
				return INDEX_NONE;
			}

			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize * Generator->GetNumChannels());
			constexpr int32 WarmUpBlocks = 4;
			constexpr int32 MeasuredBlocks = 8;
			for (int32 Block = 0; Block < WarmUpBlocks; ++Block)
			{
				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
			}
			const int32 Before = Table->GetNumRowsMaterialized();
			for (int32 Block = 0; Block < MeasuredBlocks; ++Block)
			{
				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
			}
			return (Table->GetNumRowsMaterialized() - Before) / MeasuredBlocks;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatMixerWritingTranscodesReuseScratchTest,
		"Audio.Metasound.Cat.Mixer.WritingTranscodesReuseScratch",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatMixerWritingTranscodesReuseScratchTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!CanRun(*this))
		{
			return true;
		}

		// Before the generators are built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		// The same graph with the second input skipped at zero gain is the baseline, so only the second transcode differs.
		const int32 Mixed = RowsPerBlockForWritingMix(*this, 1.f);
		const int32 Skipped = RowsPerBlockForWritingMix(*this, 0.f);
		AddInfo(FString::Printf(TEXT("Rows materialized per block: %d mixed, %d with the second input skipped."), Mixed, Skipped));
		UTEST_TRUE("Both graphs measured", Mixed != INDEX_NONE && Skipped != INDEX_NONE);
		UTEST_EQUAL("A second writing transcode reuses the scratch rather than allocating", Mixed, Skipped);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
