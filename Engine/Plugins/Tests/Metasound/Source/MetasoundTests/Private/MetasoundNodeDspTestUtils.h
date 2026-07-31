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
		UE_LOG(LogMetaSound, Error, TEXT("Resolving the highest registered version of '%s' needs editor-only data. Pin a version with AtVersion instead."), *ClassName.ToString());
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
		checkf(InSignal.Num() <= InputBuffer->Num(), TEXT("Test signal of %d samples does not fit a block of %d samples"), InSignal.Num(), InputBuffer->Num());
		FMemory::Memcpy(InputBuffer->GetData(), InSignal.GetData(), InSignal.Num() * sizeof(float));
		InInputData.BindReadVertex(InInputVertex, InputBuffer);

		if (!InInputData.IsVertexBound(InInputVertex))
		{
			UE_LOG(LogMetaSound, Error, TEXT("Could not bind the test signal to input vertex '%s': the node has no input with that name."), InInputVertex);
			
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
