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

namespace MetasoundNodeTestsPrivate
{
	// How the shared inputs for an equivalence case are produced.
	enum class EEquivalenceInput : uint8
	{
		Fuzz,          // Fuzz every input through the registry (scalars, triggers, buffers, and so on).
		GeneratedSine  // Pin one audio input to a known waveform, then fuzz the rest.
	};

	// One old-vs-new pair to run through NodesAreEquivalent. Each side names a node with AtVersion, so a version bump cannot
	// silently match the wrong registration, or with AtHighestVersion to track whatever is registered now. Adding coverage is
	// one row.
	struct FNodeEquivalenceCase
	{
		const TCHAR* Description = nullptr;

		FNodeUnderTest OldNode;
		FNodeUnderTest NewNode;

		float Tolerance = 0.f;
		EEquivalenceInput Input = EEquivalenceInput::Fuzz;

		// GeneratedSine cases only: the audio input vertex to bind the signal to (Abs uses "Input", Clamp uses "In").
		const TCHAR* AudioInputVertex = TEXT("Input");
	};

	// The node pairs to check. Until the replacement nodes exist each row is the same node on both sides, so this smoke
	// tests the harness across data types. Point the new key at the replacement per row as each one lands.
	const TArray<FNodeEquivalenceCase>& GetEquivalenceCases()
	{
		static const TArray<FNodeEquivalenceCase> Cases =
		{
			// Abs resolves by highest version rather than pinning one, which keeps that resolution path exercised by the suite.
			// The report records the version each row actually ran, since the row itself no longer states it.
			{ TEXT("AbsInt32"), AtHighestVersion({ "AbsoluteValue", "Abs", "Int32" }), AtHighestVersion({ "AbsoluteValue", "Abs", "Int32" }), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsFloat"), AtHighestVersion({ "AbsoluteValue", "Abs", "Float" }), AtHighestVersion({ "AbsoluteValue", "Abs", "Float" }), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsTime"),  AtHighestVersion({ "AbsoluteValue", "Abs", "Time" }),  AtHighestVersion({ "AbsoluteValue", "Abs", "Time" }),  0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsAudio"), AtHighestVersion({ "AbsoluteValue", "Abs", "Audio" }), AtHighestVersion({ "AbsoluteValue", "Abs", "Audio" }), 0.f, EEquivalenceInput::GeneratedSine },

			// Clamp fuzzes its In/Min/Max inputs. The audio variant pins "In" to the sine and fuzzes Min/Max as noise buffers,
			// which puts the clamp range in an arbitrary order per sample. Both nodes still see the identical range.
			{ TEXT("ClampInt32"), AtVersion({ "Clamp", "Clamp", "Int32" }, 1, 0), AtVersion({ "Clamp", "Clamp", "Int32" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("ClampFloat"), AtVersion({ "Clamp", "Clamp", "Float" }, 1, 0), AtVersion({ "Clamp", "Clamp", "Float" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("ClampAudio"), AtVersion({ "Clamp", "Clamp", "Audio" }, 1, 0), AtVersion({ "Clamp", "Clamp", "Audio" }, 1, 0), 0.f, EEquivalenceInput::GeneratedSine, TEXT("In") },

			// Min and Max take two operands "A" and "B". The audio variants pin "A" to the sine and fuzz "B".
			{ TEXT("MinInt32"), AtVersion({ "Min", "Min", "Int32" }, 1, 0), AtVersion({ "Min", "Min", "Int32" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MinFloat"), AtVersion({ "Min", "Min", "Float" }, 1, 0), AtVersion({ "Min", "Min", "Float" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MinAudio"), AtVersion({ "Min", "Min", "Audio" }, 1, 0), AtVersion({ "Min", "Min", "Audio" }, 1, 0), 0.f, EEquivalenceInput::GeneratedSine, TEXT("A") },
			{ TEXT("MaxInt32"), AtVersion({ "Max", "Max", "Int32" }, 1, 0), AtVersion({ "Max", "Max", "Int32" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MaxFloat"), AtVersion({ "Max", "Max", "Float" }, 1, 0), AtVersion({ "Max", "Max", "Float" }, 1, 0), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MaxAudio"), AtVersion({ "Max", "Max", "Audio" }, 1, 0), AtVersion({ "Max", "Max", "Audio" }, 1, 0), 0.f, EEquivalenceInput::GeneratedSine, TEXT("A") },

			// Math nodes are version 1.1, namespace "UE", primary input "PrimaryOperand", output "Out". The int32 fuzz range
			// is bounded (see TTestTypeFuzzValue<int32>) so these binary ops cannot overflow or divide by zero. Audio variants
			// pin "PrimaryOperand" to the sine and fuzz the additional operand.
			{ TEXT("AddFloat"),       AtVersion({ "UE", "Add", "Float" },       1, 1), AtVersion({ "UE", "Add", "Float" },       1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AddTime"),        AtVersion({ "UE", "Add", "Time" },        1, 1), AtVersion({ "UE", "Add", "Time" },        1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AddInt32"),       AtVersion({ "UE", "Add", "Int32" },       1, 1), AtVersion({ "UE", "Add", "Int32" },       1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AddAudio"),       AtVersion({ "UE", "Add", "Audio" },       1, 1), AtVersion({ "UE", "Add", "Audio" },       1, 1), 0.f, EEquivalenceInput::GeneratedSine, TEXT("PrimaryOperand") },

			{ TEXT("SubtractFloat"),  AtVersion({ "UE", "Subtract", "Float" },  1, 1), AtVersion({ "UE", "Subtract", "Float" },  1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("SubtractTime"),   AtVersion({ "UE", "Subtract", "Time" },   1, 1), AtVersion({ "UE", "Subtract", "Time" },   1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("SubtractInt32"),  AtVersion({ "UE", "Subtract", "Int32" },  1, 1), AtVersion({ "UE", "Subtract", "Int32" },  1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("SubtractAudio"),  AtVersion({ "UE", "Subtract", "Audio" },  1, 1), AtVersion({ "UE", "Subtract", "Audio" },  1, 1), 0.f, EEquivalenceInput::GeneratedSine, TEXT("PrimaryOperand") },

			{ TEXT("MultiplyFloat"),  AtVersion({ "UE", "Multiply", "Float" },  1, 1), AtVersion({ "UE", "Multiply", "Float" },  1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MultiplyInt32"),  AtVersion({ "UE", "Multiply", "Int32" },  1, 1), AtVersion({ "UE", "Multiply", "Int32" },  1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("MultiplyAudio"),  AtVersion({ "UE", "Multiply", "Audio" },  1, 1), AtVersion({ "UE", "Multiply", "Audio" },  1, 1), 0.f, EEquivalenceInput::GeneratedSine, TEXT("PrimaryOperand") },

			{ TEXT("DivideFloat"),    AtVersion({ "UE", "Divide", "Float" },    1, 1), AtVersion({ "UE", "Divide", "Float" },    1, 1), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("DivideInt32"),    AtVersion({ "UE", "Divide", "Int32" },    1, 1), AtVersion({ "UE", "Divide", "Int32" },    1, 1), 0.f, EEquivalenceInput::Fuzz },

			{ TEXT("ModuloInt32"),    AtVersion({ "UE", "Modulo", "Int32" },    1, 1), AtVersion({ "UE", "Modulo", "Int32" },    1, 1), 0.f, EEquivalenceInput::Fuzz },

			{ TEXT("PowerFloat"),     AtVersion({ "UE", "Power", "Float" },     1, 1), AtVersion({ "UE", "Power", "Float" },     1, 1), 0.f, EEquivalenceInput::Fuzz },

			{ TEXT("LogarithmFloat"), AtVersion({ "UE", "Logarithm", "Float" }, 1, 1), AtVersion({ "UE", "Logarithm", "Float" }, 1, 1), 0.f, EEquivalenceInput::Fuzz },
		};
		return Cases;
	}
}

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
