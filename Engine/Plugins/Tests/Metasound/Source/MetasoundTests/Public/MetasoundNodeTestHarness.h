// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetasoundNodeInterface.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FAutomationTestBase;

// Drives a MetaSound operator in isolation. Inputs and output comparison go through the data type registry, so a test never
// names the C++ type of a pin. Compiled out of Test and Shipping builds.
namespace MetasoundNodeTestsPrivate
{
	// How to fill the inputs the caller does not bind explicitly. Random is the fuzz mode used for equivalence checks.
	enum class EInputFuzzMode : uint8
	{
		Default,
		Random
	};

	// A built operator plus the vertex data its inputs and outputs are bound into, and its per block functions.
	// Built once so a caller can run it repeatedly. IsValid is false when the operator failed to build.
	struct FPreparedOperator
	{
		TUniquePtr<Metasound::IOperator> Operator;
		Metasound::FVertexInterfaceData VertexData;
		Metasound::IOperator::FExecuteFunction Execute = nullptr;
		Metasound::IOperator::FPostExecuteFunction PostExecute = nullptr;

		bool IsValid() const { return Operator.IsValid(); }
	};

	// Lets a test bind specific inputs (for example a GenerateSineWave buffer) before the harness fills the rest. Returns false
	// if it could not bind what it intended to, which the harness treats as a test failure.
	using FInputInitializer = TUniqueFunction<bool(Metasound::FInputVertexInterfaceData&, const Metasound::FOperatorSettings&)>;

	// Builds and binds an operator ready to run. InBindExplicitInputs binds chosen inputs, the rest are filled per
	// InFuzzRemaining. On failure, including an initializer that returns false, it logs a test error and returns an invalid
	// operator (IsValid false) rather than asserting.
	METASOUNDTESTS_API FPreparedOperator PrepareOperator(FAutomationTestBase& InTest, const Metasound::INode& InNode,
		const Metasound::FOperatorSettings& InSettings, EInputFuzzMode InFuzzRemaining = EInputFuzzMode::Default,
		FInputInitializer InBindExplicitInputs = {});

	// Runs the operator for InNumBlocks blocks, calling Execute then PostExecute each block. Both functions are optional.
	METASOUNDTESTS_API void RunNode(FPreparedOperator& InOp, int32 InNumBlocks = 1);

	// Checks two nodes are equivalent: matching input and output interfaces, and equal outputs both at initialization and
	// after InNumBlocks blocks on the same inputs. Tolerance at or below zero means exact. Outputs with no registry test
	// support or no equality are skipped, and every difference (interface or value, plus the phase) is logged. A value difference
	// also logs the input values that produced it, so a failure found on fuzzed inputs can be reproduced.
	// InBindSharedInputs binds inputs both nodes share (for example a generated signal) before the rest are filled per InFuzz.
	METASOUNDTESTS_API bool NodesAreEquivalent(FAutomationTestBase& InTest, const Metasound::INode& InOldNode,
		const Metasound::INode& InNewNode, const Metasound::FOperatorSettings& InSettings, float InTolerance = 0.f,
		int32 InNumBlocks = 1, EInputFuzzMode InFuzz = EInputFuzzMode::Random, FInputInitializer InBindSharedInputs = {});
}

#endif // WITH_DEV_AUTOMATION_TESTS
