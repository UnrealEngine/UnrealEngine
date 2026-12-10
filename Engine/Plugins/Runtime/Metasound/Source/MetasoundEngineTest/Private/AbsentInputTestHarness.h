// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BufferTableLeverScope.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::AbsentInputs
{
	// Any fixed value will do; -1, the Seed pin's default, seeds from the clock and makes two runs differ.
	constexpr int32 NoiseSeedValue = 1;


	inline void RenderBlocks(FMetasoundGenerator& InGenerator, int32 InNumBlocks)
	{
		FAudioBuffer Interleaved{ InGenerator.OperatorSettings.GetNumFramesPerBlock() * InGenerator.GetNumChannels() };
		const TArrayView<float> InterleavedView = Interleaved.GetOrCreateView();

		for (int32 Block = 0; Block < InNumBlocks; ++Block)
		{
			InGenerator.OnGenerateAudio(InterleavedView.GetData(), InterleavedView.Num());
		}
	}

	inline TArray<float> RenderAndCapture(FMetasoundGenerator& InGenerator, int32 InNumBlocks)
	{
		const int32 NumSamplesPerBlock = InGenerator.OperatorSettings.GetNumFramesPerBlock() * InGenerator.GetNumChannels();

		TArray<float> Captured;
		Captured.AddZeroed(NumSamplesPerBlock * InNumBlocks);

		for (int32 Block = 0; Block < InNumBlocks; ++Block)
		{
			InGenerator.OnGenerateAudio(Captured.GetData() + Block * NumSamplesPerBlock, NumSamplesPerBlock);
		}

		return Captured;
	}

	inline FNodeClassName NoiseClass()
	{
		return { StandardNodes::Namespace, TEXT("Noise"), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	inline FNodeClassName GainClass()
	{
		return { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") };
	}

	inline FNodeClassName GrainDelayClass()
	{
		return { StandardNodes::Namespace, TEXT("GrainDelayNode"), StandardNodes::AudioVariant };
	}

	inline Frontend::FNodeHandle AddDrivableGain(FNodeTestGraphBuilder& InBuilder, const FName& InGainInputName)
	{
		const Frontend::FNodeHandle GainNode = InBuilder.AddNode(GainClass(), 1);
		if (GainNode->IsValid()
			&& !InBuilder.AddAndConnectDataReferenceInput(GainNode, "AdditionalOperands", GetMetasoundDataTypeName<float>(), InGainInputName)->IsValid())
		{
			// Callers treat an invalid gain as a build failure, which a gain that cannot be driven is.
			return Frontend::INodeController::GetInvalidHandle();
		}

		return GainNode;
	}

	using Metasound::EngineTest::FScopedBufferTableLever;
}

#endif // WITH_DEV_AUTOMATION_TESTS
