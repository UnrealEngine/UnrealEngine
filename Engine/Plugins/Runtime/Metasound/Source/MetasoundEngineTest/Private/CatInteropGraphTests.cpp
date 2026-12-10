// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundEnvironment.h"
#include "MetasoundVertexData.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::CatInterop
{
	namespace Private
	{
		const FNodeClassName SineAudio { StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant };
		const FNodeClassName CatMake { TEXT("Experimental"), TEXT("CatMakeOperator"), NAME_None };
		const FNodeClassName CatBreak { TEXT("Experimental"), TEXT("CatBreakOperator"), NAME_None };
		const FNodeClassName CatMixer { TEXT("CatAudioMixer"), TEXT("CAT Mixer Node"), NAME_None };

		// Mono's single channel is front centre, so that is what both nodes call its pin.
		const FName MonoFormat = TEXT("Cat:Mono1Dot0");
		const FName MonoChannel = TEXT("FC");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 8;

		// Break defaults to stereo. Its config struct is private to MetasoundStandardNodes, hence reflection.
		bool SetCatNodeFormat(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, const FName InFormat)
		{
			using namespace Frontend;

			const FNodeClassRegistryKey Key { InNode->GetClassMetadata() };
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Config =
				INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(Key);
			if (!Config.IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("%s carries no node configuration to set a format on."), *Key.ToString()));
				return false;
			}

			const FNameProperty* FormatProperty = FindFProperty<FNameProperty>(Config.GetScriptStruct(), TEXT("Format"));
			if (FormatProperty == nullptr)
			{
				InTest.AddError(FString::Printf(TEXT("%s has no Format property."), *Key.ToString()));
				return false;
			}

			FormatProperty->SetPropertyValue_InContainer(Config.GetMutableMemory(), InFormat);
			InNode->SetNodeConfiguration(MoveTemp(Config));

			return true;
		}

		// Sine -> Make -> Break -> out, all mono. Null if the build failed.
		TUniquePtr<FMetasoundGenerator> BuildMakeBreakGenerator(FAutomationTestBase& InTest)
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Make = Builder.AddNode(CatMake, 1);
			const Frontend::FNodeHandle Break = Builder.AddNode(CatBreak, 1);
			if (!Make->IsValid() || !Break->IsValid())
			{
				InTest.AddError(TEXT("CAT nodes are not registered."));
				return nullptr;
			}

			// Set before connecting, since the format decides the pins.
			if (!Sine->IsValid()
				|| !SetCatNodeFormat(InTest, Break, MonoFormat)
				|| !FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Make, MonoChannel)
				|| !FNodeTestGraphBuilder::ConnectNodes(Make, TEXT("Output"), Break, TEXT("Input")))
			{
				InTest.AddError(TEXT("Could not build Sine -> Make -> Break."));
				return nullptr;
			}

			Builder.AddAndConnectDataReferenceOutput(Break, MonoChannel, GetMetasoundDataTypeName<FAudioBuffer>());

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (!Generator.IsValid())
			{
				InTest.AddError(TEXT("Could not create the generator."));
			}
			return Generator;
		}

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		// A node's operator, built with every CAT input stereo and every float input at 1, as a static graph would build it.
		// RebindCatInputs then swaps the CAT inputs for mono values and binds the way a dynamic graph does after an edge change.
		struct FReboundCatOperator
		{
			FReboundCatOperator()
				: Table(32, BlockSize, TEXT("CatRebindTest"))
				, Settings(SampleRate, static_cast<float>(SampleRate) / BlockSize)
			{
				Settings.SetAudioBufferTable(&Table);

				// A stereo source, which is what the Mixer's default Source format choice reads.
				Environment.SetValue<FName>(Frontend::SourceInterface::Environment::SourceFormatName, TEXT("Cat:Stereo2Dot0"));
			}

			bool Build(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode)
			{
				using namespace Frontend;

				FInputVertexInterface Inputs;
				for (const FConstInputHandle& Input : InNode->GetConstInputs())
				{
					Inputs.Add(FInputDataVertex(Input->GetName(), Input->GetDataType(), FDataVertexMetadata{}));
				}
				FOutputVertexInterface Outputs;
				for (const FConstOutputHandle& Output : InNode->GetConstOutputs())
				{
					Outputs.Add(FOutputDataVertex(Output->GetName(), Output->GetDataType(), FDataVertexMetadata{}, EVertexAccessType::Reference));
				}
				Interface = FVertexInterface(MoveTemp(Inputs), MoveTemp(Outputs));

				const TConstStructView<FMetaSoundFrontendNodeConfiguration> Config = InNode->GetNodeConfiguration();
				Node = INodeClassRegistry::Get()->CreateNode(FNodeClassRegistryKey { InNode->GetClassMetadata() },
					FNodeData { TEXT("RebindTest"), FGuid::NewGuid(), Interface, Config.IsValid() ? Config.Get().GetOperatorData() : nullptr });
				if (!Node.IsValid())
				{
					InTest.AddError(TEXT("Could not create the node."));
					return false;
				}

				FInputVertexInterfaceData InputData(Interface.GetInputInterface());
				BindInputs(InputData, TEXT("Cat:Stereo2Dot0"));

				FBuildResults Results;
				Operator = Node->GetDefaultOperatorFactory()->CreateOperator(FBuildOperatorParams(*Node, Settings, InputData, Environment), Results);
				if (!Operator.IsValid() || !Operator->GetExecuteFunction())
				{
					InTest.AddError(TEXT("Could not create an executable operator."));
					return false;
				}
				return true;
			}

			void RebindCatInputs()
			{
				FInputVertexInterfaceData InputData(Interface.GetInputInterface());
				BindInputs(InputData, TEXT("Cat:Mono1Dot0"));
				Operator->BindInputs(InputData);

				OutputData = MakeUnique<FOutputVertexInterfaceData>(Interface.GetOutputInterface());
				Operator->BindOutputs(*OutputData);
			}

			void Execute()
			{
				for (const FChannelAgnosticTypeWriteRef& Cat : CatInputs)
				{
					const TArrayView<float> Channel = Cat->GetOrCreateChannel(0);
					for (float& Sample : Channel)
					{
						Sample = 1.0f;
					}
				}
				Operator->GetExecuteFunction()(Operator.Get());
			}

			Audio::FAudioBufferTable Table;
			FOperatorSettings Settings;
			FMetasoundEnvironment Environment;
			FVertexInterface Interface;
			TUniquePtr<INode> Node;
			TUniquePtr<IOperator> Operator;
			TUniquePtr<FOutputVertexInterfaceData> OutputData;
			TArray<FChannelAgnosticTypeWriteRef> CatInputs;

		private:
			void BindInputs(FInputVertexInterfaceData& InOutInputData, const FName InCatFormat)
			{
				CatInputs.Reset();
				for (const FInputDataVertex& Vertex : Interface.GetInputInterface())
				{
					if (Vertex.DataTypeName == GetMetasoundDataTypeName<float>())
					{
						InOutInputData.SetVertex(Vertex.VertexName, FAnyDataReference(TDataReadReference<float>::CreateNew(1.0f)));
					}
					else if (IsCastable(Vertex.DataTypeName, GetMetasoundDataTypeName<FChannelAgnosticType>()))
					{
						FChannelAgnosticTypeWriteRef Cat = FChannelAgnosticTypeWriteRef::CreateNew(Settings, InCatFormat);
						InOutInputData.SetVertex(Vertex.VertexName, FAnyDataReference(FChannelAgnosticTypeReadRef(Cat)));
						CatInputs.Add(MoveTemp(Cat));
					}
				}
			}
		};
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		float RenderPeak(FMetasoundGenerator& InGenerator)
		{
			TArray<float> Output;
			Output.SetNumZeroed(BlockSize);

			float Peak = 0.0f;
			for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
			{
				InGenerator.OnGenerateAudio(Output.GetData(), Output.Num());

				Peak = FMath::Max(Peak, Audio::ArrayMaxAbsValue(Output));
			}
			return Peak;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropMakeBreakForwardsTest,
		"Audio.Metasound.CatInterop.MakeBreakForwardsOneRow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropMakeBreakForwardsTest::RunTest(const FString&)
	{
		using namespace Private;

		const EngineTest::FScopedBufferTableLever Lever(1);

		TUniquePtr<FMetasoundGenerator> Generator = BuildMakeBreakGenerator(*this);
		if (!Generator.IsValid())
		{
			return !HasAnyErrors();
		}

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		const float Peak = RenderPeak(*Generator);

		AddInfo(FString::Printf(TEXT("Peak %d row(s), materialised %d over %d block(s), %d clone(s)."),
			Table->GetPeakResidentRows(), Table->GetNumRowsMaterialized(), Table->GetNumBlocks(), Table->GetNumClones()));

		UTEST_TRUE(FString::Printf(TEXT("The chain produced audio (peak %f)"), Peak), Peak > 0.0f);

		// Make and Break forward, so one row serves all three vertices.
		UTEST_EQUAL("Sine, CAT channel and graph output share one row", Table->GetPeakResidentRows(), 1);
		UTEST_EQUAL("Nothing copied a shared row", Table->GetNumClones(), 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropMakeBreakInlineTest,
		"Audio.Metasound.CatInterop.MakeBreakWithInlineBuffers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropMakeBreakInlineTest::RunTest(const FString&)
	{
		using namespace Private;

		// Lever off: the audio buffers are inline, so Make and Break have to copy.
		const EngineTest::FScopedBufferTableLever Lever(0);

		TUniquePtr<FMetasoundGenerator> Generator = BuildMakeBreakGenerator(*this);
		if (!Generator.IsValid())
		{
			return !HasAnyErrors();
		}

		// CAT has no storage without a table, so the graph gets one even with the lever off.
		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("A graph using CAT built a buffer table", Table);

		const float Peak = RenderPeak(*Generator);
		UTEST_TRUE(FString::Printf(TEXT("The chain produced audio (peak %f)"), Peak), Peak > 0.0f);
		UTEST_TRUE("The CAT channel wrote a row", Table->GetNumRowsMaterialized() > 0);

		return true;
	}

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropMixerRebindTest,
		"Audio.Metasound.CatInterop.MixerRebindsToAnotherFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropMixerRebindTest::RunTest(const FString&)
	{
		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Mixer = Builder.AddNode(Private::CatMixer, 1);
		UTEST_TRUE("Added a Mixer", Mixer->IsValid());

		Private::FReboundCatOperator Rebound;
		UTEST_TRUE("Built the Mixer's operator, stereo from its stereo input", Rebound.Build(*this, Mixer));
		Rebound.RebindCatInputs();
		Rebound.Execute();

		const FAnyDataReference* OutRef = Rebound.OutputData->FindDataReference(Mixer->GetConstOutputs()[0]->GetName());
		UTEST_NOT_NULL("The Mixer's output is bound", OutRef);
		const FChannelAgnosticTypeReadRef Out = OutRef->GetDataReadReference<FChannelAgnosticType>();
		UTEST_EQUAL("The output stays stereo", Out->NumChannels(), 2);

		// A mono source upmixes into both sides equally; the stale stereo transcoder would feed FL alone.
		const TArrayView<const float> Left = Out->GetChannel(0);
		const TArrayView<const float> Right = Out->GetChannel(1);
		UTEST_TRUE("Both sides carry the mono input", !Left.IsEmpty() && !Right.IsEmpty() && Left.Last() > 0.0f && Right.Last() > 0.0f);
		UTEST_TRUE("Equally", FMath::IsNearlyEqual(Left.Last(), Right.Last()));
		return true;
	}
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropNoCatUnusedTableTest,
		"Audio.Metasound.CatInterop.GraphWithoutCatLeavesTableUnused",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropNoCatUnusedTableTest::RunTest(const FString&)
	{
		const EngineTest::FScopedBufferTableLever Lever(0);

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(Private::SineAudio, 1);
		UTEST_TRUE("Added a sine", Sine->IsValid());
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>());

		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(Private::SampleRate, Private::BlockSize);
		UTEST_TRUE("Created the generator", Generator.IsValid());

		UTEST_TRUE("The sine still plays", Private::RenderPeak(*Generator) > 0.0f);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("Every generator leases a buffer table, even with tables off", Table);
		UTEST_EQUAL("Without CAT nothing wrote a row", Table->GetNumRowsMaterialized(), 0);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
