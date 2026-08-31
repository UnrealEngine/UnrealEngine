// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioTest/AudioTestSignalGenerators.h"
#include "Containers/UnrealString.h"
#include "DSP/AlignedBuffer.h"
#include "HAL/PlatformTime.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDataReference.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendQuery.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundLog.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundVertexData.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

// Setup the node DSP tests share: the settings every operator is built at, node creation straight from the registry, input
// binding, and the block calibration the perf tests time against. Split out so the node-agnostic sweep and the per-node
// directed tests can live in separate files without either one owning the other's helpers.
namespace MetasoundNodeTestsPrivate
{
	// How many times per second Execute() runs. Does not affect the per-sample math under test.
	constexpr float TestBlockRateInHz = 100.f;

	// One channel per FAudioBuffer, so tests feed a mono signal.
	constexpr uint16 MonoChannelCount = 1;

	// How many blocks an old-vs-new comparison runs before its outputs are checked. More than one so a node whose state only
	// diverges after the first block is still caught.
	constexpr int32 ComparisonNumBlocks = 4;

	// Warmup settles caches, then the timed iterations give a stable median.
	constexpr int32 PerfNumWarmupIterations = 8;
	constexpr int32 PerfNumIterations = 32;

	// Each iteration runs a batch sized to take about this long. Calibrating to a duration instead of a fixed count keeps
	// timing stable whether a block is cheap (Abs) or expensive (a reverb). The cap guards against runaway on cheap work.
	constexpr double PerfTargetIterationSeconds = 0.04;
	constexpr int32 PerfMaxBlocksPerIteration = 1 << 20; // 2^20

	inline const Metasound::FOperatorSettings& GetTestOperatorSettings()
	{
		// Match the signal generator sample rate so input and operator agree.
		static const Metasound::FOperatorSettings Settings{ static_cast<Metasound::FSampleRate>(AudioTest::SignalDefaults::SampleRate), TestBlockRateInHz };
		return Settings;
	}

	// Names one node to build, either pinned to an exact registration or tracking whatever is registered now. AtVersion and
	// AtHighestVersion are the two ways to make one, so a call site always states which of the two it meant.
	struct FNodeUnderTest
	{
		Metasound::FNodeClassName ClassName;

		// Unset means resolve the highest registered version at run time.
		TOptional<FMetasoundFrontendVersionNumber> Version;
	};

	// Set a specific node version so a version bump cannot silently change what is being compared.
	inline FNodeUnderTest AtVersion(const Metasound::FNodeClassName& InClassName, int32 InMajorVersion, int32 InMinorVersion)
	{
		return FNodeUnderTest{ InClassName, FMetasoundFrontendVersionNumber{ InMajorVersion, InMinorVersion } };
	}

	// Tracks whatever version is registered now, for when a replacement node's version is still moving. The trade is that the
	// case no longer records what it verified, which is why CreateNativeNode reports the version it resolved to.
	inline FNodeUnderTest AtHighestVersion(const Metasound::FNodeClassName& InClassName)
	{
		return FNodeUnderTest{ InClassName };
	}

	// How the shared inputs for an equivalence case are produced.
	enum class EEquivalenceInput : uint8
	{
		Fuzz,          // Fuzz every input through the registry (scalars, triggers, buffers, and so on).
		GeneratedSine  // Pin one audio input to a known waveform, then fuzz the rest.
	};

	// One old-vs-new pair, shared by every test that sweeps the node table. Adding coverage is one row.
	struct FNodeEquivalenceCase
	{
		const TCHAR* Description = nullptr;

		// FMetasoundNodeMigrationSymmetryTest reads this half and nothing else, and skips a row that uses AtHighestVersion.
		// That lookup drops deprecated classes, so an unpinned old half stops resolving the moment its replacement lands.
		FNodeUnderTest OldNode;

		FNodeUnderTest NewNode;

		// Only float, FTime and FAudioBuffer outputs honor it, and zero compares every type exactly.
		// FMetasoundNodeMigrationSymmetryTest is the one test that ignores it and always compares exactly.
		float Tolerance = 0.f;

		EEquivalenceInput Input = EEquivalenceInput::Fuzz;

		// GeneratedSine cases only: the audio input vertex to bind the signal to (Abs uses "Input", Clamp uses "In").
		const TCHAR* AudioInputVertex = TEXT("Input");
	};

	// The node pairs to check, until the replacement nodes exist each row is the same
	// node on both sides, so this smoke tests the harness across data types. Point the new key at the replacement per row as
	// each one lands.
	inline const TArray<FNodeEquivalenceCase>& GetEquivalenceCases()
	{
		static const TArray<FNodeEquivalenceCase> Cases =
		{
			// Using at highest version for the new node as an example of how it can be used in these tests. Currently resolves to the same as the pinned version of the
			// old node but adds coverage to this path.
			{ TEXT("AbsInt32"), AtVersion({ "AbsoluteValue", "Abs", "Int32" }, 1, 0), AtHighestVersion({ "AbsoluteValue", "Abs", "Int32" }), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsFloat"), AtVersion({ "AbsoluteValue", "Abs", "Float" }, 1, 0), AtHighestVersion({ "AbsoluteValue", "Abs", "Float" }), 0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsTime"),  AtVersion({ "AbsoluteValue", "Abs", "Time" },  1, 0), AtHighestVersion({ "AbsoluteValue", "Abs", "Time" }),  0.f, EEquivalenceInput::Fuzz },
			{ TEXT("AbsAudio"), AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0), AtHighestVersion({ "AbsoluteValue", "Abs", "Audio" }), 0.f, EEquivalenceInput::GeneratedSine },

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



	// Resolves a node under test to the registry key to build from. Returns an invalid key when nothing matches, which for
	// AtHighestVersion also covers every registered version being flagged deprecated, since the search engine filters those
	// out. That is the expected miss for the old half of a migration pair once the migration lands.
	inline Metasound::Frontend::FNodeClassRegistryKey ResolveNodeKey(const FNodeUnderTest& InNode)
	{
		using namespace Metasound::Frontend;

		const FMetasoundFrontendClassName ClassName{ InNode.ClassName };

		if (InNode.Version.IsSet())
		{
			return FNodeClassRegistryKey{ EMetasoundFrontendClassType::External, ClassName, *InNode.Version };
		}

#if WITH_EDITORONLY_DATA
		FMetaSoundClassInfo ClassInfo;
		if (ISearchEngine::Get().FindClassWithHighestVersion(ClassName, ClassInfo))
		{
			return ClassInfo.ToRegistryKey();
		}
#else // WITH_EDITORONLY_DATA
		// FindClassWithHighestVersion is editor only, so a non-editor build can only honor an explicit version.
		UE_LOGF(LogMetaSound, Error, "Resolving the highest registered version of '%ls' needs editor-only data. Pin a version with AtVersion instead.", *ClassName.ToString());
#endif // WITH_EDITORONLY_DATA

		return FNodeClassRegistryKey::GetInvalid();
	}

	// Resolves InNode, records the key it resolved to so the test report says which version actually ran, then pulls that node
	// straight from the registry with no Builder or document, so a test can drive one operator in isolation. Adds a test error
	// naming which step failed, so a caller only has to check the result for null.
	inline TUniquePtr<Metasound::INode> CreateNativeNode(FAutomationTestBase& InTest, const FNodeUnderTest& InNode)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FNodeClassRegistryKey Key = ResolveNodeKey(InNode);
		if (!Key.IsValid())
		{
			InTest.AddError(FString::Printf(TEXT("No node class registered for '%s' at %s"), *InNode.ClassName.ToString(),
				InNode.Version.IsSet() ? TEXT("the requested version") : TEXT("any non-deprecated version")));

			return TUniquePtr<INode>();
		}

		InTest.AddInfo(FString::Printf(TEXT("Resolved '%s' to %s"), *InNode.ClassName.ToString(), *Key.ToString()));

		INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();

		FVertexInterface VertexInterface;
		if (!Registry.FindDefaultVertexInterface(Key, VertexInterface))
		{
			InTest.AddError(FString::Printf(TEXT("%s is registered but exposes no default vertex interface"), *Key.ToString()));

			return TUniquePtr<INode>();
		}

		TUniquePtr<INode> Node = Registry.CreateNode(Key, FNodeData{ "TestNode", FGuid(), MoveTemp(VertexInterface) });
		if (!Node.IsValid())
		{
			InTest.AddError(FString::Printf(TEXT("The registry declined to create a node for %s"), *Key.ToString()));
		}

		return Node;
	}

	// Copies InSignal into the node's audio input vertex so the operator reads exactly this signal. The vertex name varies
	// per node (Abs uses "Input", Clamp uses "In"). Returns false when that name is not an input on the node.
	// The harness turns a false return into a test failure.
	// Must run before CreateDefaultsIfNotBound, because BindReadVertex adopts an already-set reference instead of binding ours.
	inline bool BindAudioSignal(const Audio::FAlignedFloatBuffer& InSignal, Metasound::FInputVertexInterfaceData& InInputData, const Metasound::FOperatorSettings& InSettings, const TCHAR* InInputVertex = TEXT("Input"))
	{
		using namespace Metasound;

		TDataWriteReference<FAudioBuffer> InputBuffer = TDataWriteReference<FAudioBuffer>::CreateNew(InSettings);
		const TArrayView<float> InputView = InputBuffer->GetOrCreateView();
		checkf(InSignal.Num() <= InputView.Num(), TEXT("Test signal of %d samples does not fit a block of %d samples"), InSignal.Num(), InputView.Num());
		FMemory::Memcpy(InputView.GetData(), InSignal.GetData(), InSignal.Num() * sizeof(float));
		InInputData.BindReadVertex(InInputVertex, InputBuffer);

		if (!InInputData.IsVertexBound(InInputVertex))
		{
			UE_LOGF(LogMetaSound, Error, "Could not bind the test signal to input vertex '%ls': the node has no input with that name.", InInputVertex);
			
			return false;
		}

		return true;
	}

	// Doubles the batch until one takes at least PerfTargetIterationSeconds (or hits the cap), then returns that count.
	inline int32 CalibrateBlockCount(TFunctionRef<void()> InRunOneBlock)
	{
		int32 BlocksPerIteration = 1;
		while (BlocksPerIteration < PerfMaxBlocksPerIteration)
		{
			const double StartSeconds = FPlatformTime::Seconds();
			for (int32 Block = 0; Block < BlocksPerIteration; ++Block)
			{
				InRunOneBlock();
			}

			if (FPlatformTime::Seconds() - StartSeconds >= PerfTargetIterationSeconds)
			{
				break;
			}

			BlocksPerIteration *= 2;
		}

		return BlocksPerIteration;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
