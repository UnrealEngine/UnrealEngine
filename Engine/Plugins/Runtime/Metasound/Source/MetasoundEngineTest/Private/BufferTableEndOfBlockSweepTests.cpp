// Copyright Epic Games, Inc. All Rights Reserved.

#include "Algo/AnyOf.h"
#include "BufferTableLeverScope.h"
#include "CatNodeTestHelpers.h"
#include "Containers/Array.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "NodeTestGraphBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::BufferTableEndOfBlockSweep
{
	namespace Private
	{
		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 16;

		struct FRender
		{
			TArray<float> Samples;
			TArray<float> OutputAfterRender;
			int32 RowsHeldBetweenBlocks = INDEX_NONE;
			bool bRendered = false;
		};

		// Sine -> Add (both operands) -> output, rendered NumBlocks blocks with the sweep cvar set as asked.
		FRender Render(FAutomationTestBase& InTest, const bool bInSweepAtEndOfBlock)
		{
			FRender Result;
			const EngineTest::FScopedBufferTableLever Lever(1);
			const FScopedCVar<bool> Sweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), bInSweepAtEndOfBlock, "BufferTableEndOfBlockSweepTest");
			if (!InTest.TestTrue(TEXT("au.AudioBuffer.UseTable was found"), Lever.IsValid()))
			{
				return Result;
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(CatNodeTest::SineAudio, 1);
			const Frontend::FNodeHandle Add = Builder.AddNode({ StandardNodes::Namespace, TEXT("Add"), StandardNodes::AudioVariant }, 1);
			if (!InTest.TestTrue(TEXT("Nodes were created"), Sine->IsValid() && Add->IsValid())
				|| !InTest.TestTrue(TEXT("Sine -> Add"), FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("PrimaryOperand"))
					&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("AdditionalOperands"))))
			{
				return Result;
			}
			Builder.AddAndConnectDataReferenceOutput(Add, TEXT("Out"), GetMetasoundDataTypeName<FAudioBuffer>());

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			const Audio::FAudioBufferTable* Table = Generator.IsValid() ? Generator->GetBufferTable() : nullptr;
			if (!InTest.TestNotNull(TEXT("Built the generator with a buffer table"), Table))
			{
				return Result;
			}

			Result.Samples.SetNumZeroed(BlockSize * NumBlocks);
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				Generator->OnGenerateAudio(Result.Samples.GetData() + Block * BlockSize, BlockSize);
			}
			Result.RowsHeldBetweenBlocks = Table->GetNumResidentRows();

			// What a host reading the output after OnGenerateAudio sees.
			const TOptional<FAudioBufferReadRef> Output = Generator->GetOutputReadReference<FAudioBuffer>(TEXT("Out"));
			if (InTest.TestTrue(TEXT("Found the graph output"), Output.IsSet()))
			{
				Result.OutputAfterRender = TArray<float>((*Output)->GetView());
			}
			Result.bRendered = true;
			return Result;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferTableEndOfBlockSweepTest,
		"Audio.Metasound.BufferLifetimes.SweepAtEndOfBlockKeepsOnlyGraphOutputs",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferTableEndOfBlockSweepTest::RunTest(const FString&)
	{
		using namespace Private;

		const FRender Held = Render(*this, false);
		const FRender Swept = Render(*this, true);
		UTEST_TRUE("Both renders ran", Held.bRendered && Swept.bRendered);

		// The Add's output is the graph output and stays; the Sine's row feeding it goes.
		UTEST_EQUAL("Without the sweep, both of the last block's rows are held", Held.RowsHeldBetweenBlocks, 2);
		UTEST_EQUAL("With the sweep, only the graph output's row is held", Swept.RowsHeldBetweenBlocks, 1);
		UTEST_EQUAL("The output still reads a full block after OnGenerateAudio", Swept.OutputAfterRender.Num(), BlockSize);
		UTEST_TRUE("And reads what the generator rendered", Swept.OutputAfterRender == Held.OutputAfterRender);
		UTEST_TRUE("The audio is identical", Held.Samples == Swept.Samples);
		UTEST_TRUE("The audio is not silence", Algo::AnyOf(Swept.Samples, [](const float InSample) { return InSample != 0.0f; }));
		return true;
	}

	namespace Private
	{
		struct FCatRender
		{
			TArray<float> Interleaved;
			TArray<TArray<float>> CatChannelsAfterRender;
			int32 RowsHeldBetweenBlocks = INDEX_NONE;
			bool bRendered = false;
		};

		// Sine -> Add -> audio output and Point Source -> stereo CAT output, with the lever and the sweep as asked.
		FCatRender RenderCat(FAutomationTestBase& InTest, const int32 InUseTable, const bool bInSweepAtEndOfBlock)
		{
			using namespace CatNodeTest;

			FCatRender Result;
			const EngineTest::FScopedBufferTableLever Lever(InUseTable);
			const FScopedCVar<bool> Sweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), bInSweepAtEndOfBlock, "BufferTableEndOfBlockSweepCatTest");
			if (!InTest.TestTrue(TEXT("au.AudioBuffer.UseTable was found"), Lever.IsValid()))
			{
				return Result;
			}

			const FName StereoFormat = TEXT("Cat:Stereo2Dot0");
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Add = Builder.AddNode({ StandardNodes::Namespace, TEXT("Add"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Source = AddPointSource(InTest, Builder, StereoFormat, -30.f, 0.f);
			if (!InTest.TestTrue(TEXT("Nodes were created"), Sine->IsValid() && Add->IsValid() && Source->IsValid())
				|| !InTest.TestTrue(TEXT("Sine -> Add -> Point Source"), FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("PrimaryOperand"))
					&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("AdditionalOperands"))
					&& FNodeTestGraphBuilder::ConnectNodes(Add, TEXT("Out"), Source, TEXT("Input"))))
			{
				return Result;
			}
			Builder.AddAndConnectDataReferenceOutput(Add, TEXT("Out"), GetMetasoundDataTypeName<FAudioBuffer>(), TEXT("Out"));
			Builder.AddAndConnectDataReferenceOutput(Source, TEXT("Output"), StereoFormat, TEXT("Cat"), /*bIsAudioOutput=*/false);

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			const Audio::FAudioBufferTable* Table = Generator.IsValid() ? Generator->GetBufferTable() : nullptr;
			if (!InTest.TestNotNull(TEXT("Built the generator with a buffer table"), Table))
			{
				return Result;
			}

			Result.Interleaved.SetNumZeroed(BlockSize * NumBlocks);
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				Generator->OnGenerateAudio(Result.Interleaved.GetData() + Block * BlockSize, BlockSize);
			}
			Result.RowsHeldBetweenBlocks = Table->GetNumResidentRows();

			const TOptional<FChannelAgnosticTypeReadRef> Cat = Generator->GetOutputReadReference<FChannelAgnosticType>(TEXT("Cat"));
			if (InTest.TestTrue(TEXT("Found the CAT output"), Cat.IsSet()))
			{
				for (int32 Channel = 0; Channel < (*Cat)->NumChannels(); ++Channel)
				{
					Result.CatChannelsAfterRender.Add(TArray<float>((*Cat)->GetChannel(Channel)));
				}
			}
			Result.bRendered = true;
			return Result;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferTableEndOfBlockSweepCatTest,
		"Audio.Metasound.BufferLifetimes.SweepAtEndOfBlockKeepsCatOutputs",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferTableEndOfBlockSweepCatTest::RunTest(const FString&)
	{
		using namespace Private;

		const Frontend::FNodeClassRegistryKey PointSourceKey(EMetasoundFrontendClassType::External, CatNodeTest::PointSource, 1, 0);
		if (!Frontend::INodeClassRegistry::Get()->IsNodeRegistered(PointSourceKey))
		{
			AddInfo(TEXT("Point Source is not registered, so MetasoundExperimental is off. Nothing to check."));
			return true;
		}

		// CAT always stores its channels in the table, so the lever only decides whether the audio output does too.
		for (const int32 UseTable : { 0, 1 })
		{
			const FCatRender Held = RenderCat(*this, UseTable, false);
			const FCatRender Swept = RenderCat(*this, UseTable, true);
			UTEST_TRUE(*FString::Printf(TEXT("Both renders ran, UseTable=%d"), UseTable), Held.bRendered && Swept.bRendered);

			const int32 ExpectedRows = UseTable == 1 ? 3 : 2;
			UTEST_EQUAL(*FString::Printf(TEXT("Only the graph outputs' rows are held, UseTable=%d"), UseTable), Swept.RowsHeldBetweenBlocks, ExpectedRows);
			UTEST_EQUAL(*FString::Printf(TEXT("The CAT output is stereo, UseTable=%d"), UseTable), Swept.CatChannelsAfterRender.Num(), 2);
			for (int32 Channel = 0; Channel < Swept.CatChannelsAfterRender.Num(); ++Channel)
			{
				UTEST_EQUAL(*FString::Printf(TEXT("CAT channel %d reads a full block after OnGenerateAudio, UseTable=%d"), Channel, UseTable),
					Swept.CatChannelsAfterRender[Channel].Num(), BlockSize);
			}
			UTEST_TRUE(*FString::Printf(TEXT("The CAT channels read what the generator rendered, UseTable=%d"), UseTable),
				Swept.CatChannelsAfterRender == Held.CatChannelsAfterRender);
			UTEST_TRUE(*FString::Printf(TEXT("The audio is identical, UseTable=%d"), UseTable), Swept.Interleaved == Held.Interleaved);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferTableRetainedRedeliveredTest,
		"Audio.Metasound.BufferLifetimes.RetainedRowSurvivesRedelivery",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferTableRetainedRedeliveredTest::RunTest(const FString&)
	{
		using namespace Private;

		TOptional<EngineTest::FScopedBufferTableLever> Lever;
		Lever.Emplace(1);
		UTEST_TRUE("au.AudioBuffer.UseTable was found", Lever->IsValid());

		FOperatorSettings Settings(SampleRate, static_cast<float>(SampleRate) / BlockSize);
		Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock(), TEXT("RetainedRedeliveredTest"));
		Settings.SetAudioBufferTable(Table.Get());
		FAudioBufferWriteRef Buffer = FAudioBufferWriteRef::CreateNew(Settings);
		Audio::ArraySetToConstantInplace(Buffer->GetOrCreateView(), 0.25f);
		UTEST_TRUE("Built against the table", Buffer->IsTableBacked());

		// A lever flip detaches the buffer, the generator marks it as a graph output meanwhile, and the next Reset
		// hands back the same table, so the handle keeps its table id and gets no new handle.
		Lever.Reset();
		Lever.Emplace(0);
		Buffer->SetAudioBufferTable(Table.Get());
		Buffer->SetRetained(true);
		Lever.Reset();
		Lever.Emplace(1);
		Buffer->SetAudioBufferTable(Table.Get());
		Audio::ArraySetToConstantInplace(Buffer->GetOrCreateView(), 0.5f);

		Table->RecycleAllRows(Audio::ERecycleRows::KeepRetained);
		UTEST_FALSE("The output the host reads after the block survives the end-of-block sweep", Buffer->IsAbsent());
		UTEST_EQUAL("And still holds the block's samples", Buffer->GetView()[0], 0.5f);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
