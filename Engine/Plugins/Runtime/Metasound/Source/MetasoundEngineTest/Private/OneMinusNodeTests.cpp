// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::Nodes::OneMinus
{
	// One Minus (Float): 1 - X should map 0 -> 1, 0.5 -> 0.5, 1 -> 0.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundOneMinusFloatNodeTest,
		"Audio.Metasound.Nodes.OneMinus.Float",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundOneMinusFloatNodeTest::RunTest(const FString&)
	{
		TUniquePtr<FMetasoundGenerator> Generator = FNodeTestGraphBuilder::MakeSingleNodeGraph(
			{ StandardNodes::Namespace, TEXT("OneMinus"), GetMetasoundDataTypeName<float>() }, 1);
		UTEST_NOT_NULL("Created generator", Generator.Get());

		TOptional<TDataReadReference<float>> Output = Generator->GetOutputReadReference<float>("Out");
		UTEST_TRUE("Got float output", Output.IsSet());

		// The generator advances one block per OnGenerateAudio call; give it a scratch buffer to render into.
		const int32 NumFrames = Generator->OperatorSettings.GetNumFramesPerBlock();
		TArray<float> ScratchBuffer;
		ScratchBuffer.SetNumZeroed(NumFrames);

		// SetInputValue writes the input data reference immediately (it is not queued), and a single render
		// executes the graph once. OneMinus is stateless, so one block per input reflects the new value.
		Generator->SetInputValue("In", 0.0f);
		Generator->OnGenerateAudio(ScratchBuffer.GetData(), ScratchBuffer.Num());
		UTEST_TRUE("1 - 0 == 1", FMath::IsNearlyEqual(**Output, 1.0f));

		Generator->SetInputValue("In", 0.5f);
		Generator->OnGenerateAudio(ScratchBuffer.GetData(), ScratchBuffer.Num());
		UTEST_TRUE("1 - 0.5 == 0.5", FMath::IsNearlyEqual(**Output, 0.5f));

		Generator->SetInputValue("In", 1.0f);
		Generator->OnGenerateAudio(ScratchBuffer.GetData(), ScratchBuffer.Num());
		UTEST_TRUE("1 - 1 == 0", FMath::IsNearlyEqual(**Output, 0.0f));

		return true;
	}
}

#endif
