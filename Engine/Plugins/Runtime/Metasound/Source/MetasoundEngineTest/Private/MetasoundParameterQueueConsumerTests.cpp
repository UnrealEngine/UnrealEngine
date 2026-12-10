// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Async/Async.h"
#include "HAL/IConsoleManager.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundParameterTransmitter.h"
#include "MetasoundPrimitives.h"
#include "NodeTestGraphBuilder.h"
#include "UObject/NameTypes.h"

#include <atomic>

namespace Metasound::Test::ParameterQueueConsumer
{
	using FDataChannel = FParameterDataChannel;

	static const FLazyName InputName = "TestInput";
	static const FLazyName OutputName = "TestOutput";
	static constexpr FSampleRate SampleRate = 48000;
	static constexpr int32 NumSamplesPerBlock = 128;
	static constexpr int32 NumUpdates = 20000;

	static TUniquePtr<FMetasoundGenerator> BuildGeneratorOnChannel(const TSharedPtr<FDataChannel>& InDataChannel)
	{
		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle InputNode = Builder.AddInput(InputName, GetMetasoundDataTypeName<float>());
		const Frontend::FNodeHandle OutputNode = Builder.AddOutput(OutputName, GetMetasoundDataTypeName<float>(), false);
		if (!FNodeTestGraphBuilder::ConnectNodes(InputNode, InputName, OutputNode, OutputName))
		{
			return nullptr;
		}

		Builder.AddOutput("Audio", GetMetasoundDataTypeName<FAudioBuffer>());
		return Builder.BuildGenerator(SampleRate, NumSamplesPerBlock, InDataChannel);
	}

	static void EnqueueFloat(FDataChannel& InDataChannel, float InValue)
	{
		InDataChannel.GetQueue().Enqueue(FMetaSoundParameterTransmitter::FParameter{ InputName, FLiteral(InValue) });
	}

	static void RenderBlock(FMetasoundGenerator& InGenerator)
	{
		TArray<float> RenderBuffer;
		RenderBuffer.SetNumUninitialized(NumSamplesPerBlock);
		InGenerator.OnGenerateAudio(RenderBuffer.GetData(), NumSamplesPerBlock);
	}

	static float ReadOutput(FMetasoundGenerator& InGenerator)
	{
		const TOptional<TDataReadReference<float>> OutputRef = InGenerator.GetOutputReadReference<float>(OutputName);
		return OutputRef.IsSet() ? *OutputRef.GetValue() : TNumericLimits<float>::Lowest();
	}
}

// Covers FParameterQueueGate and the way FMetasoundGenerator drains its parameter queue through it.
// TSpscQueue allows one consumer, so a generator must skip its drain when it cannot take the gate.
TEST_CLASS(MetasoundParameterQueueConsumerTests, "Audio.Metasound.ParameterQueue.SingleConsumer")
{
	static constexpr const TCHAR* GuardCVarName = TEXT("au.MetaSound.Parameter.EnableSingleConsumerGuard");

	IConsoleVariable* GuardCVar = nullptr;
	int32 OriginalGuard = 1;
	TSharedPtr<Metasound::Test::ParameterQueueConsumer::FDataChannel> Channel;

	BEFORE_EACH()
	{
		using namespace Metasound::Test::ParameterQueueConsumer;

		GuardCVar = IConsoleManager::Get().FindConsoleVariable(GuardCVarName);
		ASSERT_THAT(IsNotNull(GuardCVar, TEXT("Found the single consumer guard CVar")));
		OriginalGuard = GuardCVar->GetInt();
		GuardCVar->Set(1, ECVF_SetByCode);

		Channel = MakeShared<FDataChannel>();
	}

	AFTER_EACH()
	{
		Channel.Reset();
		if (GuardCVar)
		{
			GuardCVar->Set(OriginalGuard, ECVF_SetByCode);
		}
	}

	TEST_METHOD(Gate_AdmitsOneHolderAtATime)
	{
		ASSERT_THAT(IsTrue(Channel->GetGate().TryEnter(), TEXT("The first consumer enters")));
		ASSERT_THAT(IsFalse(Channel->GetGate().TryEnter(), TEXT("A second consumer is refused")));

		Channel->GetGate().Exit();
		ASSERT_THAT(IsTrue(Channel->GetGate().TryEnter(), TEXT("The gate admits a consumer again after Exit")));
		Channel->GetGate().Exit();
	}

	TEST_METHOD(Gate_NeverAdmitsTwoThreadsAtOnce)
	{
		constexpr int32 NumThreads = 4;
		constexpr int32 NumAttempts = 200000;

		std::atomic<int32> NumInside{ 0 };
		std::atomic<int32> MaxInside{ 0 };

		TArray<TFuture<int32>> Workers;
		for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Workers.Add(Async(EAsyncExecution::Thread, [GatePtr = &Channel->GetGate(), InsideCount = &NumInside, MaxCount = &MaxInside]()
			{
				int32 NumEntries = 0;
				for (int32 AttemptIndex = 0; AttemptIndex < NumAttempts; ++AttemptIndex)
				{
					if (GatePtr->TryEnter())
					{
						const int32 Inside = InsideCount->fetch_add(1, std::memory_order_acq_rel) + 1;
						int32 Observed = MaxCount->load(std::memory_order_relaxed);
						while (Inside > Observed && !MaxCount->compare_exchange_weak(Observed, Inside, std::memory_order_relaxed))
						{
						}

						InsideCount->fetch_sub(1, std::memory_order_acq_rel);
						GatePtr->Exit();
						++NumEntries;
					}
				}
				return NumEntries;
			}));
		}

		int32 TotalEntries = 0;
		for (TFuture<int32>& Worker : Workers)
		{
			TotalEntries += Worker.Get();
		}

		ASSERT_THAT(IsTrue(TotalEntries > 0, TEXT("Some thread entered the gate")));
		ASSERT_THAT(AreEqual(1, MaxInside.load(), TEXT("Never more than one thread inside the gate")));
	}

	TEST_METHOD(Gate_ReportsContentionOnce)
	{
		ASSERT_THAT(IsTrue(Channel->GetGate().TryClaimContentionReport(), TEXT("The first report is claimed")));
		ASSERT_THAT(IsFalse(Channel->GetGate().TryClaimContentionReport(), TEXT("Later reports are not")));
	}

	TEST_METHOD(Generator_SkipsDrainWhileAnotherConsumerHoldsTheGate)
	{
		using namespace Metasound::Test::ParameterQueueConsumer;

		TestRunner->AddExpectedErrorPlain(TEXT("skipped draining a parameter queue"), EAutomationExpectedErrorFlags::Contains, 1);

		const TUniquePtr<Metasound::FMetasoundGenerator> Generator = BuildGeneratorOnChannel(Channel);
		ASSERT_THAT(IsNotNull(Generator.Get(), TEXT("Built the generator")));

		ASSERT_THAT(IsTrue(Channel->GetGate().TryEnter(), TEXT("Another consumer holds the gate")));

		EnqueueFloat(*Channel, 2.0f);
		RenderBlock(*Generator);
		RenderBlock(*Generator);
		ASSERT_THAT(AreEqual(1, Channel->GetQueue().Num(), TEXT("The generator left the update queued")));

		Channel->GetGate().Exit();
		RenderBlock(*Generator);
		ASSERT_THAT(AreEqual(0, Channel->GetQueue().Num(), TEXT("The generator drained once the gate was free")));
		ASSERT_THAT(IsNear(2.0f, ReadOutput(*Generator), UE_SMALL_NUMBER, TEXT("The update reached the graph")));
	}

	TEST_METHOD(GuardDisabled_GeneratorIgnoresTheGate)
	{
		using namespace Metasound::Test::ParameterQueueConsumer;

		GuardCVar->Set(0, ECVF_SetByCode);

		const TUniquePtr<Metasound::FMetasoundGenerator> Generator = BuildGeneratorOnChannel(Channel);
		ASSERT_THAT(IsNotNull(Generator.Get(), TEXT("Built the generator")));

		ASSERT_THAT(IsTrue(Channel->GetGate().TryEnter(), TEXT("Another consumer holds the gate")));

		EnqueueFloat(*Channel, 3.0f);
		RenderBlock(*Generator);
		Channel->GetGate().Exit();

		ASSERT_THAT(AreEqual(0, Channel->GetQueue().Num(), TEXT("A generator built with the guard off ignores the gate")));
		ASSERT_THAT(IsNear(3.0f, ReadOutput(*Generator), UE_SMALL_NUMBER, TEXT("The update reached the graph")));
	}

	TEST_METHOD(TwoGeneratorsOnOneQueue_DrainEveryUpdateOnce)
	{
		using namespace Metasound::Test::ParameterQueueConsumer;

		TUniquePtr<Metasound::FMetasoundGenerator> GeneratorA = BuildGeneratorOnChannel(Channel);
		TUniquePtr<Metasound::FMetasoundGenerator> GeneratorB = BuildGeneratorOnChannel(Channel);
		ASSERT_THAT(IsNotNull(GeneratorA.Get(), TEXT("Built generator A")));
		ASSERT_THAT(IsNotNull(GeneratorB.Get(), TEXT("Built generator B")));

		// Two generators on one queue is the fault the gate contains, so a skipped drain is expected here.
		TestRunner->AddExpectedErrorPlain(TEXT("skipped draining a parameter queue"), EAutomationExpectedErrorFlags::Contains, -1);

		std::atomic<bool> bIsProducerDone{ false };
		auto RenderUntilDone = [](Metasound::FMetasoundGenerator* InGenerator, const std::atomic<bool>* bInIsProducerDone)
		{
			TArray<float> RenderBuffer;
			RenderBuffer.SetNumUninitialized(NumSamplesPerBlock);
			while (!bInIsProducerDone->load(std::memory_order_acquire))
			{
				InGenerator->OnGenerateAudio(RenderBuffer.GetData(), NumSamplesPerBlock);
			}
		};

		TFuture<void> RendererA = Async(EAsyncExecution::Thread, [RenderUntilDone, Generator = GeneratorA.Get(), bIsDone = &bIsProducerDone]()
		{
			RenderUntilDone(Generator, bIsDone);
		});
		TFuture<void> RendererB = Async(EAsyncExecution::Thread, [RenderUntilDone, Generator = GeneratorB.Get(), bIsDone = &bIsProducerDone]()
		{
			RenderUntilDone(Generator, bIsDone);
		});

		for (int32 UpdateIndex = 0; UpdateIndex < NumUpdates; ++UpdateIndex)
		{
			EnqueueFloat(*Channel, static_cast<float>(UpdateIndex));
		}

		bIsProducerDone.store(true, std::memory_order_release);
		RendererA.Wait();
		RendererB.Wait();

		RenderBlock(*GeneratorA);
		ASSERT_THAT(AreEqual(0, Channel->GetQueue().Num(), TEXT("Every update was consumed exactly once")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
