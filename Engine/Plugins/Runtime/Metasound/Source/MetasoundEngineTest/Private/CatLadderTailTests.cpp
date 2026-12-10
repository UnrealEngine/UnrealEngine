// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/AudioBufferLifetime.h"
#include "DSP/Filter.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertexData.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// The CAT Ladder rings each channel out after its input goes absent, then leaves that channel absent once the tail is under the
// absence threshold, and resets the channel's filter when input comes back. Each test drives the operator directly, sweeping
// the table at every block start as the generator does, and checks against a plain FLadderFilter per channel.
//////////////////////////////////////////////////////////////////////////

namespace Metasound::Test::CatLadderTail
{
	namespace Private
	{
		const FNodeClassName CatLadder { TEXT("Experimental"), TEXT("Ladder Filter"), TEXT("Audio") };

		constexpr FSampleRate SampleRate = 48000;
		// Short, so a slow resonant tail has blocks that sit inside one zero crossing.
		constexpr int32 BlockSize = 64;
		constexpr float Cutoff = 20.0f;
		// Resonant enough to ring, short of the near-oscillation at 10 that takes minutes to decay at this cutoff.
		constexpr float Resonance = 5.0f;
		constexpr int32 NumDrivenBlocks = 8;
		// Longer than the slowest tail here takes to ring out.
		constexpr int32 MaxTailBlocks = 30 * SampleRate / BlockSize;
		constexpr float AudibleTail = 1e-5f;

		// Deterministic, so the reference and the operator see the same samples.
		struct FNoise
		{
			uint32 State = 0x12345678u;

			void Fill(TArrayView<float> OutSamples)
			{
				for (float& Sample : OutSamples)
				{
					State = State * 1664525u + 1013904223u;
					Sample = static_cast<float>(State >> 8) / static_cast<float>(1 << 24) * 2.0f - 1.0f;
				}
			}
		};

		struct FReferenceLadder
		{
			Audio::FLadderFilter Filter;

			FReferenceLadder()
			{
				Filter.Init(SampleRate, 1);
				// The same order the node sets them in.
				Filter.SetQ(Resonance);
				Filter.SetFrequency(Cutoff);
				Filter.Update();
			}

			void Process(TConstArrayView<float> InSamples, TArrayView<float> OutSamples)
			{
				Filter.ProcessAudio(InSamples.GetData(), InSamples.Num(), OutSamples.GetData());
			}
		};

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		struct FCatLadderOperator
		{
			explicit FCatLadderOperator(const FName InFormat)
				: Table(32, BlockSize, TEXT("CatLadderTailTest"))
				, Settings(SampleRate, static_cast<float>(SampleRate) / BlockSize)
				, Format(InFormat)
			{
				Settings.SetAudioBufferTable(&Table);
			}

			bool Build(FAutomationTestBase& InTest)
			{
				using namespace Frontend;

				FNodeTestGraphBuilder Builder;
				const FNodeHandle NodeHandle = Builder.AddNode(CatLadder, 1);
				if (!NodeHandle->IsValid())
				{
					InTest.AddError(TEXT("Could not add the CAT Ladder."));
					return false;
				}

				FInputVertexInterface Inputs;
				for (const FConstInputHandle& Input : NodeHandle->GetConstInputs())
				{
					Inputs.Add(FInputDataVertex(Input->GetName(), Input->GetDataType(), FDataVertexMetadata{}));
				}
				FOutputVertexInterface Outputs;
				for (const FConstOutputHandle& Output : NodeHandle->GetConstOutputs())
				{
					Outputs.Add(FOutputDataVertex(Output->GetName(), Output->GetDataType(), FDataVertexMetadata{}, EVertexAccessType::Reference));
				}
				Interface = FVertexInterface(MoveTemp(Inputs), MoveTemp(Outputs));

				Node = INodeClassRegistry::Get()->CreateNode(FNodeClassRegistryKey { NodeHandle->GetClassMetadata() },
					FNodeData { TEXT("CatLadderTailTest"), FGuid::NewGuid(), Interface, nullptr });
				if (!Node.IsValid())
				{
					InTest.AddError(TEXT("Could not create the node."));
					return false;
				}

				FInputVertexInterfaceData InputData(Interface.GetInputInterface());
				InputData.SetVertex(TEXT("Cutoff Frequency"), FAnyDataReference(TDataReadReference<float>::CreateNew(Cutoff)));
				InputData.SetVertex(TEXT("Resonance"), FAnyDataReference(TDataReadReference<float>::CreateNew(Resonance)));
				CatInput = FChannelAgnosticTypeWriteRef::CreateNew(Settings, Format);
				InputData.SetVertex(TEXT("In"), FAnyDataReference(FChannelAgnosticTypeReadRef(CatInput.GetValue())));

				FBuildResults Results;
				Operator = Node->GetDefaultOperatorFactory()->CreateOperator(FBuildOperatorParams(*Node, Settings, InputData, Environment), Results);
				if (!Operator.IsValid() || !Operator->GetExecuteFunction())
				{
					InTest.AddError(TEXT("Could not create an executable operator."));
					return false;
				}

				FOutputVertexInterfaceData OutputData(Interface.GetOutputInterface());
				Operator->BindOutputs(OutputData);
				const FAnyDataReference* OutRef = OutputData.FindDataReference(TEXT("Out"));
				if (OutRef == nullptr)
				{
					InTest.AddError(TEXT("The output isn't bound."));
					return false;
				}
				CatOutput = OutRef->GetDataReadReference<FChannelAgnosticType>();
				return true;
			}

			// Starts a block the way the generator does, so last block's rows are gone and an unwritten channel reads absent.
			void BeginBlock()
			{
				Table.RecycleAllRows();
			}

			TArrayView<float> DriveChannel(const int32 InChannel)
			{
				return CatInput.GetValue()->GetOrCreateChannel(InChannel);
			}

			void Execute()
			{
				Operator->GetExecuteFunction()(Operator.Get());
			}

			TConstArrayView<float> GetOutput(const int32 InChannel) const
			{
				return CatOutput.GetValue()->GetChannel(InChannel);
			}

			Audio::FAudioBufferTable Table;
			FOperatorSettings Settings;
			FName Format;
			FMetasoundEnvironment Environment;
			FVertexInterface Interface;
			TUniquePtr<INode> Node;
			TUniquePtr<IOperator> Operator;
			TOptional<FChannelAgnosticTypeWriteRef> CatInput;
			TOptional<FChannelAgnosticTypeReadRef> CatOutput;
		};
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		bool IsBitExact(TConstArrayView<float> InA, TConstArrayView<float> InB)
		{
			return InA.Num() == InB.Num() && FMemory::Memcmp(InA.GetData(), InB.GetData(), InA.Num() * sizeof(float)) == 0;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatLadderTailGoesAbsentTest,
		"Audio.Metasound.CatLadderTail.TailGoesAbsentAndStays",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatLadderTailGoesAbsentTest::RunTest(const FString&)
	{
		using namespace Private;

		FCatLadderOperator Ladder(TEXT("Cat:Mono1Dot0"));
		UTEST_TRUE("Built the CAT Ladder", Ladder.Build(*this));

		FNoise Noise;
		FReferenceLadder Reference;
		TArray<float> Silence;
		Silence.SetNumZeroed(BlockSize);
		TArray<float> ReferenceOut;
		ReferenceOut.SetNumZeroed(BlockSize);

		for (int32 Block = 0; Block < NumDrivenBlocks; ++Block)
		{
			Ladder.BeginBlock();
			const TArrayView<float> In = Ladder.DriveChannel(0);
			Noise.Fill(In);
			Reference.Process(In, ReferenceOut);
			Ladder.Execute();
		}

		// The reference keeps ringing on silence, as the table-off render would, so it measures what going absent drops.
		int32 FirstAbsent = INDEX_NONE;
		int32 NumReappeared = 0;
		float DroppedPeak = 0.0f;
		for (int32 Block = 0; Block < MaxTailBlocks; ++Block)
		{
			Ladder.BeginBlock();
			Reference.Process(Silence, ReferenceOut);
			Ladder.Execute();

			const bool bAbsent = Ladder.GetOutput(0).IsEmpty();
			if (bAbsent && FirstAbsent == INDEX_NONE)
			{
				FirstAbsent = Block;
			}
			if (FirstAbsent != INDEX_NONE)
			{
				NumReappeared += bAbsent ? 0 : 1;
				DroppedPeak = FMath::Max(DroppedPeak, Audio::ArrayMaxAbsValue(ReferenceOut));
			}
		}

		UTEST_TRUE("The ringing channel went absent", FirstAbsent != INDEX_NONE);
		UTEST_EQUAL("And stayed absent", NumReappeared, 0);
		UTEST_TRUE(FString::Printf(TEXT("Only an inaudible tail was dropped (peak %g)"), DroppedPeak), DroppedPeak < AudibleTail);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatLadderTailResumeTest,
		"Audio.Metasound.CatLadderTail.ResumeMatchesAResetFilter",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatLadderTailResumeTest::RunTest(const FString&)
	{
		using namespace Private;

		FCatLadderOperator Ladder(TEXT("Cat:Mono1Dot0"));
		UTEST_TRUE("Built the CAT Ladder", Ladder.Build(*this));

		FNoise Noise;
		for (int32 Block = 0; Block < NumDrivenBlocks; ++Block)
		{
			Ladder.BeginBlock();
			Noise.Fill(Ladder.DriveChannel(0));
			Ladder.Execute();
		}

		int32 TailBlocks = 0;
		do
		{
			Ladder.BeginBlock();
			Ladder.Execute();
		}
		while (!Ladder.GetOutput(0).IsEmpty() && ++TailBlocks < MaxTailBlocks);
		UTEST_TRUE("The channel went absent", Ladder.GetOutput(0).IsEmpty());

		// Right after the cut, so whatever the filter still carried would show in the resumed output.
		FReferenceLadder Fresh;
		TArray<float> Expected;
		Expected.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < 4; ++Block)
		{
			Ladder.BeginBlock();
			const TArrayView<float> In = Ladder.DriveChannel(0);
			Noise.Fill(In);
			Fresh.Process(In, Expected);
			Ladder.Execute();

			UTEST_TRUE(FString::Printf(TEXT("Resumed block %d matches a filter started from rest"), Block), IsBitExact(Ladder.GetOutput(0), Expected));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatLadderTailPerChannelTest,
		"Audio.Metasound.CatLadderTail.ChannelsGateApart",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatLadderTailPerChannelTest::RunTest(const FString&)
	{
		using namespace Private;

		FCatLadderOperator Ladder(TEXT("Cat:Stereo2Dot0"));
		UTEST_TRUE("Built the CAT Ladder", Ladder.Build(*this));

		FNoise Noise;
		FReferenceLadder Left;
		TArray<float> Silence;
		Silence.SetNumZeroed(BlockSize);
		TArray<float> LeftExpected;
		LeftExpected.SetNumZeroed(BlockSize);

		// Both driven, then the right goes quiet while the left keeps playing, until the right's tail is gone.
		for (int32 Block = 0; Block < NumDrivenBlocks; ++Block)
		{
			Ladder.BeginBlock();
			const TArrayView<float> LeftIn = Ladder.DriveChannel(0);
			Noise.Fill(LeftIn);
			Left.Process(LeftIn, LeftExpected);
			Noise.Fill(Ladder.DriveChannel(1));
			Ladder.Execute();
		}
		int32 TailBlocks = 0;
		do
		{
			Ladder.BeginBlock();
			const TArrayView<float> LeftIn = Ladder.DriveChannel(0);
			Noise.Fill(LeftIn);
			Left.Process(LeftIn, LeftExpected);
			Ladder.Execute();
			UTEST_TRUE("The playing channel is untouched by the other's tail", IsBitExact(Ladder.GetOutput(0), LeftExpected));
		}
		while (!Ladder.GetOutput(1).IsEmpty() && ++TailBlocks < MaxTailBlocks);
		UTEST_TRUE("The quiet channel went absent while the other played", Ladder.GetOutput(1).IsEmpty());

		// Now the left stops and rings while the right comes back.
		FReferenceLadder Right;
		TArray<float> RightExpected;
		RightExpected.SetNumZeroed(BlockSize);
		for (int32 Block = 0; Block < 4; ++Block)
		{
			Ladder.BeginBlock();
			Left.Process(Silence, LeftExpected);
			const TArrayView<float> RightIn = Ladder.DriveChannel(1);
			Noise.Fill(RightIn);
			Right.Process(RightIn, RightExpected);
			Ladder.Execute();

			UTEST_TRUE(FString::Printf(TEXT("Block %d: the ringing channel still matches its own filter"), Block), IsBitExact(Ladder.GetOutput(0), LeftExpected));
			UTEST_TRUE(FString::Printf(TEXT("Block %d: the returning channel matches a filter started from rest"), Block), IsBitExact(Ladder.GetOutput(1), RightExpected));
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
