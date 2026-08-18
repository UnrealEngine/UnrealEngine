// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace Metasound::Test::Nodes::Compressor
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundCompressorNodeBasicTest,
		"Audio.Metasound.Nodes.Compressor.Basic",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMetasoundCompressorNodeBasicTest::RunTest(const FString&)
	{
		// Make a graph with a sine oscillator going into a compressor as the audio input
		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle SineOscillator = Builder.AddNode({ StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant }, 1);
			const Frontend::FNodeHandle Compressor = Builder.AddNode({ StandardNodes::Namespace, TEXT("Compressor"), StandardNodes::AudioVariant }, 1);
			FNodeTestGraphBuilder::ConnectNodes(SineOscillator, "Audio", Compressor, "Audio");

			// Expose the input bypass pin
			Builder.AddAndConnectDataReferenceInput(Compressor, "Bypass", GetMetasoundDataTypeName<bool>());
			// Output audio and output envelope pins. The gain envelope is an FAudioBuffer but is side data,
			// not a rendered audio channel, so flag it bIsAudioOutput = false; otherwise the generator would
			// treat the graph as stereo and expect twice the interleaved samples per OnGenerateAudio call.
			Builder.AddAndConnectDataReferenceOutput(Compressor, "Gain Envelope", GetMetasoundDataTypeName<FAudioBuffer>(), NAME_None, /*bIsAudioOutput=*/false);
			Builder.AddAndConnectDataReferenceOutput(Compressor, "Audio", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator();
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		//output refs
		TOptional<TDataReadReference<FAudioBuffer>> OutputEnvelope = Generator->GetOutputReadReference<FAudioBuffer>("Gain Envelope");
		UTEST_TRUE("Got float envelope output", OutputEnvelope.IsSet());
		TOptional<TDataReadReference<FAudioBuffer>> OutputAudio = Generator->GetOutputReadReference<FAudioBuffer>("Audio");
		UTEST_TRUE("Got audio envelope output", OutputAudio.IsSet());

		//2 buffers for comparing bypassed and compressed audio outputs
		const int32 BlockSize = Generator->OperatorSettings.GetNumFramesPerBlock();
		FAudioBuffer TestBufferBypassed{ BlockSize };
		FAudioBuffer TestBufferWithCompression{ BlockSize };

		//set a low threshold for triggering compression
		Generator->SetInputValue("Threshold dB", -10.0f);

		//bypass the compressor, expect output envelopes to be 0
		Generator->SetInputValue("Bypass", true);

		//generate a block
		const TArrayView<float> TestBufferBypassedView = TestBufferBypassed.GetOrCreateView();
		Generator->OnGenerateAudio(TestBufferBypassedView.GetData(), TestBufferBypassedView.Num());

		//check results
		{
			UTEST_EQUAL ("Output Envelope outputs 0 if bypassed", (*OutputEnvelope)->GetView().GetData()[0], 0.0f);
			bool HadNonZeroEnvelope = false;
			for (int32 i = 0; i < BlockSize; ++i)
			{
				const float Value = (*OutputEnvelope)->GetView().GetData()[i];
				if (Value != 0.0f)
				{
					HadNonZeroEnvelope = true;
					break;
				}
			}
			UTEST_FALSE("Output Envelope should output 0 if bypassed", HadNonZeroEnvelope);
		}

		//enable dynamics compression (set bypass to false), expect non-zero output envelope
		Generator->SetInputValue("Bypass", false);

		//generate a few blocks
		constexpr int32 NumBlocksToRender = 4;
		// Safe to hoist out of the render loop, unlike a graph buffer: this is the test's own scratch that the
		// generator writes into by pointer, so nothing reallocates it between blocks.
		const TArrayView<float> TestBufferWithCompressionView = TestBufferWithCompression.GetOrCreateView();
		for (int32 i = 0; i < NumBlocksToRender; ++i)
		{
			Generator->OnGenerateAudio(TestBufferWithCompressionView.GetData(), TestBufferWithCompressionView.Num());
		}

		//check results
		{
			const TArrayView<const float> EnvelopeView = (*OutputEnvelope)->GetView();
			UTEST_TRUE("Output Envelope should have non-zero values if enabled", EnvelopeView[0] != 0.0f);
			bool HadNonZeroEnvelope = true;
			for (int32 i = 0; i < BlockSize; ++i)
			{
				const float Value = EnvelopeView[i];
				if (Value == 0.0f)
				{
					HadNonZeroEnvelope = false;
					break;
				}
			}
			UTEST_TRUE("Output Envelope should have non-zero values if enabled", HadNonZeroEnvelope);
		}

		//compare bypassed and compression-enabled buffers, expect buffers to contain different values after compression
		{
			bool BuffersContainDifferentOutputs = false;
			for (int32 i = 0; i < BlockSize; ++i)
			{
				const float ByPassedValue = TestBufferBypassed.GetOrCreateView().GetData()[i];
				const float CompressedValue = TestBufferWithCompression.GetOrCreateView().GetData()[i];
				if (ByPassedValue != CompressedValue)
				{
					BuffersContainDifferentOutputs = true;
					break;
				}

			}
			
			UTEST_TRUE("Output audio buffer with compression enabled and bypassed should produce different values", BuffersContainDifferentOutputs);
		}

		return true;
	}
}
#endif