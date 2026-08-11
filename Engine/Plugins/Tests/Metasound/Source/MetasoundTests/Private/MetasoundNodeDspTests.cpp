// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AudioTest/AudioTestSignalGenerators.h"
#include "DSP/AlignedBuffer.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeTestHarness.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundVertexData.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// Node-agnostic tests: registry and harness driven, no hardcoded per-node math. A test belongs here when its expectation
// holds for every node in the table. Directed single-node tests live in MetasoundNodeSpecificDspTests.cpp.
//////////////////////////////////////////////////////////////////////////


// Data-driven old-vs-new equivalence sweep. Each row in GetEquivalenceCases is one node pair, each side either pinned to a
// version or resolved to the highest registered one, run through NodesAreEquivalent as its own sub-test. Until the replacements
// exist each row is the same node on both sides, so this smoke tests the harness and the fuzz-and-compare path across data types.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMetasoundNodeEquivalenceTest, "Audio.Metasound.Nodes.DSPTests.Equivalence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FMetasoundNodeEquivalenceTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TArray<MetasoundNodeTestsPrivate::FNodeEquivalenceCase>& Cases = MetasoundNodeTestsPrivate::GetEquivalenceCases();
	for (int32 Index = 0; Index < Cases.Num(); ++Index)
	{
		OutBeautifiedNames.Add(Cases[Index].Description);
		OutTestCommands.Add(FString::FromInt(Index));
	}
}

bool FMetasoundNodeEquivalenceTest::RunTest(const FString& InParameters)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const TArray<FNodeEquivalenceCase>& Cases = GetEquivalenceCases();
	const int32 Index = FCString::Atoi(*InParameters);
	if (!Cases.IsValidIndex(Index))
	{
		AddError(FString::Printf(TEXT("Unknown equivalence case %s"), *InParameters));
		return false;
	}
	const FNodeEquivalenceCase& Case = Cases[Index];

	const FOperatorSettings& Settings = GetTestOperatorSettings();

	TUniquePtr<INode> OldNode = CreateNativeNode(*this, Case.OldNode);
	TUniquePtr<INode> NewNode = CreateNativeNode(*this, Case.NewNode);
	if (!OldNode.IsValid() || !NewNode.IsValid())
	{
		// CreateNativeNode already logged which key failed to resolve or build.
		return false;
	}

	// A generated sine pins one audio input to a known waveform signal rather than noise. Fuzz stays on regardless:
	// the harness skips the vertex the initializer bound and drives every remaining pin, buffers included.
	FInputInitializer BindInputs;
	if (Case.Input == EEquivalenceInput::GeneratedSine)
	{
		Audio::FAlignedFloatBuffer Signal;
		AudioTest::GenerateSineWave(Signal, Settings.GetNumFramesPerBlock(), MonoChannelCount);
		const TCHAR* AudioInputVertex = Case.AudioInputVertex;
		BindInputs = [Signal = MoveTemp(Signal), AudioInputVertex](FInputVertexInterfaceData& InInputData, const FOperatorSettings& InSettings) { return BindAudioSignal(Signal, InInputData, InSettings, AudioInputVertex); };
	}

	TestTrue(FString::Printf(TEXT("%s: old and new nodes are equivalent"), Case.Description),
		NodesAreEquivalent(*this, *OldNode, *NewNode, Settings, Case.Tolerance, /*NumBlocks*/ 4, EInputFuzzMode::Random, MoveTemp(BindInputs)));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
