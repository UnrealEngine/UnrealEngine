// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Interfaces/MetasoundFrontendSourceInterface.h"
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
			int32 WarmRowsBetweenBlocks = INDEX_NONE;
			bool bRendered = false;
		};

		// Sine -> Add (both operands) -> output, rendered NumBlocks blocks with the sweep cvar set as asked.
		FRender Render(FAutomationTestBase& InTest, const bool bInSweepAtEndOfBlock, const int32 InWarmRows)
		{
			FRender Result;
			const EngineTest::FScopedBufferTableLever Lever(1);
			const FScopedCVar<bool> Sweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), bInSweepAtEndOfBlock, "BufferTableEndOfBlockSweepTest");
			const FScopedCVar<int32> Warm(TEXT("au.AudioBuffer.WarmRows"), InWarmRows, "BufferTableEndOfBlockSweepTest");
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
			Result.WarmRowsBetweenBlocks = Table->GetNumWarmRows();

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

		// Warm rows off is the sweep as it was: the Add's output is the graph output and stays, the Sine's row feeding it goes.
		const FRender Held = Render(*this, false, 0);
		const FRender Swept = Render(*this, true, 0);
		UTEST_TRUE("Both renders ran", Held.bRendered && Swept.bRendered);
		UTEST_EQUAL("Without the sweep, both of the last block's rows are held", Held.RowsHeldBetweenBlocks, 2);
		UTEST_EQUAL("With the sweep, only the graph output's row is held", Swept.RowsHeldBetweenBlocks, 1);
		UTEST_EQUAL("The output still reads a full block after OnGenerateAudio", Swept.OutputAfterRender.Num(), BlockSize);
		UTEST_TRUE("And reads what the generator rendered", Swept.OutputAfterRender == Held.OutputAfterRender);
		UTEST_TRUE("The audio is identical", Held.Samples == Swept.Samples);
		UTEST_TRUE("The audio is not silence", Algo::AnyOf(Swept.Samples, [](const float InSample) { return InSample != 0.0f; }));

		// Warm rows on: the end sweep is unchanged; warm only changes what the next block's start does with the rows.
		const FRender WarmHeld = Render(*this, false, 1);
		const FRender WarmSwept = Render(*this, true, 1);
		UTEST_TRUE("Both warm renders ran", WarmHeld.bRendered && WarmSwept.bRendered);
		UTEST_EQUAL("With warm rows and the sweep, still only the graph output's row is held", WarmSwept.RowsHeldBetweenBlocks, 1);
		UTEST_EQUAL("The end sweep keeps no warm blocks either", WarmSwept.WarmRowsBetweenBlocks, 0);
		UTEST_TRUE("With warm rows the output reads what the generator rendered", WarmSwept.OutputAfterRender == Held.OutputAfterRender);
		UTEST_TRUE("With warm rows the audio is identical, sweep or not", WarmHeld.Samples == Held.Samples && WarmSwept.Samples == Held.Samples);
		return true;
	}

	namespace Private
	{
		struct FCatRender
		{
			TArray<float> Interleaved;
			TArray<TArray<float>> CatChannelsAfterRender;
			int32 RowsHeldBetweenBlocks = INDEX_NONE;
			int32 WarmRowsBetweenBlocks = INDEX_NONE;
			bool bRendered = false;
		};

		// Sine -> Add -> audio output and Point Source -> stereo CAT output, with the lever and the sweep as asked.
		FCatRender RenderCat(FAutomationTestBase& InTest, const int32 InUseTable, const bool bInSweepAtEndOfBlock, const int32 InWarmRows = 0)
		{
			using namespace CatNodeTest;

			FCatRender Result;
			const EngineTest::FScopedBufferTableLever Lever(InUseTable);
			const FScopedCVar<bool> Sweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), bInSweepAtEndOfBlock, "BufferTableEndOfBlockSweepCatTest");
			const FScopedCVar<int32> Warm(TEXT("au.AudioBuffer.WarmRows"), InWarmRows, "BufferTableEndOfBlockSweepCatTest");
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

			// The row counts above are the sweep with warm rows off. On, the audio and the CAT channels must not change.
			const FCatRender WarmSwept = RenderCat(*this, UseTable, true, 1);
			UTEST_TRUE(*FString::Printf(TEXT("With warm rows the audio is identical, UseTable=%d"), UseTable), WarmSwept.Interleaved == Held.Interleaved);
			UTEST_TRUE(*FString::Printf(TEXT("With warm rows the CAT channels read what was rendered, UseTable=%d"), UseTable),
				WarmSwept.CatChannelsAfterRender == Held.CatChannelsAfterRender);
		}
		return true;
	}

	namespace Private
	{
		// Sine -> Add -> audio output, plus a Finish trigger input wired to the one-shot OnFinished output.
		TUniquePtr<FMetasoundGenerator> BuildFinishable(FAutomationTestBase& InTest)
		{
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(CatNodeTest::SineAudio, 1);
			const Frontend::FNodeHandle Add = Builder.AddNode({ StandardNodes::Namespace, TEXT("Add"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Finish = Builder.AddInput(TEXT("Finish"), GetMetasoundDataTypeName<FTrigger>());
			if (!InTest.TestTrue(TEXT("Nodes were created"), Sine->IsValid() && Add->IsValid() && Finish->IsValid())
				|| !InTest.TestTrue(TEXT("Sine -> Add"), FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("PrimaryOperand"))
					&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Add, TEXT("AdditionalOperands"))))
			{
				return nullptr;
			}
			Builder.AddAndConnectDataReferenceOutput(Add, TEXT("Out"), GetMetasoundDataTypeName<FAudioBuffer>());
			Builder.AddAndConnectDataReferenceOutput(Finish, TEXT("Finish"), GetMetasoundDataTypeName<FTrigger>(),
				Frontend::SourceOneShotInterface::Outputs::OnFinished, /*bIsAudioOutput=*/false);
			return Builder.BuildGenerator(SampleRate, BlockSize);
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferTableWarmRowLifecycleTest,
		"Audio.Metasound.BufferLifetimes.WarmRowsReleasedOnFinish",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferTableWarmRowLifecycleTest::RunTest(const FString&)
	{
		using namespace Private;

		const EngineTest::FScopedBufferTableLever Lever(1);
		const FScopedCVar<int32> Warm(TEXT("au.AudioBuffer.WarmRows"), 1, "BufferTableWarmRowLifecycleTest");
		UTEST_TRUE("au.AudioBuffer.UseTable was found", Lever.IsValid());

		TArray<float> Out;
		Out.SetNumZeroed(BlockSize);

		// Pause: a voice that stops rendering keeps at most its last block's rows, and nothing grows while it is paused.
		{
			TUniquePtr<FMetasoundGenerator> Generator = BuildFinishable(*this);
			const Audio::FAudioBufferTable* Table = Generator.IsValid() ? Generator->GetBufferTable() : nullptr;
			UTEST_NOT_NULL("Built the paused generator", Table);
			for (int32 Block = 0; Block < 4; ++Block)
			{
				Generator->OnGenerateAudio(Out.GetData(), Out.Num());
			}
			const int32 HeldAtPause = Table->GetNumResidentRows();
			UTEST_TRUE("A paused voice holds at most one block of rows (the Sine and the Add)", HeldAtPause <= 2);
			UTEST_EQUAL("Nothing kept at the last boundary is left over: the block reused it all", Table->GetNumWarmRows(), 0);
		}

		// Finish: the call in which the countdown reaches end of sound gives its kept blocks back, but not the rows the host reads after it.
		{
			TUniquePtr<FMetasoundGenerator> Generator = BuildFinishable(*this);
			const Audio::FAudioBufferTable* Table = Generator.IsValid() ? Generator->GetBufferTable() : nullptr;
			UTEST_NOT_NULL("Built the finishing generator", Table);
			for (int32 Block = 0; Block < 4; ++Block)
			{
				Generator->OnGenerateAudio(Out.GetData(), Out.Num());
			}
			UTEST_TRUE("Rows are held while it plays", Table->GetNumResidentRows() > 0);

			const TOptional<FTriggerWriteRef> Finish = Generator->GetInputWriteReference<FTrigger>(TEXT("Finish"));
			UTEST_TRUE("Found the Finish input", Finish.IsSet());
			(*Finish)->TriggerFrame(0);
			Generator->OnGenerateAudio(Out.GetData(), Out.Num());
			UTEST_EQUAL("Nothing kept warm right after the finishing call", Table->GetNumWarmRows(), 0);
			const TOptional<FAudioBufferReadRef> Output = Generator->GetOutputReadReference<FAudioBuffer>(TEXT("Out"));
			UTEST_TRUE("Found the Out output", Output.IsSet());
			UTEST_EQUAL("The host still reads the finishing block after OnGenerateAudio", (*Output)->GetView().Num(), BlockSize);
		}

		// Return: a destroyed generator's table goes back to the pool holding nothing warm.
		{
			const int64 WarmBefore = Audio::AudioBufferMemory::GetWarmBytes();
			{
				TUniquePtr<FMetasoundGenerator> Generator = BuildFinishable(*this);
				UTEST_TRUE("Built the returned generator", Generator.IsValid());
				for (int32 Block = 0; Block < 4; ++Block)
				{
					Generator->OnGenerateAudio(Out.GetData(), Out.Num());
				}
			}
			UTEST_EQUAL("The warm gauge is back where it was once the table is returned", Audio::AudioBufferMemory::GetWarmBytes(), WarmBefore);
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
