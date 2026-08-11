// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "MetasoundLiteral.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeTestHarness.h"
#include "MetasoundVertex.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace MetasoundNodeTestsPrivate
{
	using namespace Metasound;

	// A node provider to handle the creation of nodes for comparison
	using FNodeProvider = TFunction<TUniquePtr<INode>()>;

	// Wraps the shared native node creation to allow easy swapping. CreateNativeNode resolves the case's version, whether it
	// was pinned with AtVersion or left to AtHighestVersion, and reports the key it built from.
	FNodeProvider MakeNativeNodeProvider(FAutomationTestBase& InTest, const FNodeUnderTest& InNode)
	{
		return [&InTest, InNode]()
			{
				return CreateNativeNode(InTest, InNode);
			};
	}

	// Compares the default literal of two input vertices. Only inputs carry a default literal.
	void CompareDefaultLiterals(const FInputDataVertex& InBaselineVertex, const FInputDataVertex& InCandidateVertex, const TCHAR* InDirection, TArray<FString>& OutMismatches)
	{
		const FLiteral BaselineLiteral = InBaselineVertex.GetDefaultLiteral();
		const FLiteral CandidateLiteral = InCandidateVertex.GetDefaultLiteral();

		if (BaselineLiteral != CandidateLiteral)
		{
			OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' default literal differs: baseline '%s' vs candidate '%s'."),
				InDirection, *InBaselineVertex.VertexName.ToString(), *LexToString(BaselineLiteral), *LexToString(CandidateLiteral)));
		}
	}

	// Output vertices have no default literal, so they resolve to this overload and have nothing to compare.
	void CompareDefaultLiterals(const FDataVertex&, const FDataVertex&, const TCHAR*, TArray<FString>&)
	{
	}

	// Compares two nodes to ensure they have the same vertexes, along with each one matching the same types
	// Ignores subinterfaces and variants
	template<typename VertexInterfaceType>
	void CompareVertexInterfaces(const VertexInterfaceType& InBaseline, const VertexInterfaceType& InCandidate, const TCHAR* InDirection, TArray<FString>& OutMismatches)
	{
		// Every baseline vertex must exist on the candidate with a matching type and access.
		for (const auto& BaselineVertex : InBaseline)
		{
			const auto* CandidateVertex = InCandidate.Find(BaselineVertex.VertexName);
			if (CandidateVertex == nullptr)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' exists on the baseline node but is missing from the candidate node."),
					InDirection, *BaselineVertex.VertexName.ToString()));
				continue;
			}

			if (BaselineVertex.DataTypeName != CandidateVertex->DataTypeName)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' data type differs: baseline '%s' vs candidate '%s'."),
					InDirection, *BaselineVertex.VertexName.ToString(), *BaselineVertex.DataTypeName.ToString(), *CandidateVertex->DataTypeName.ToString()));
			}

			if (BaselineVertex.AccessType != CandidateVertex->AccessType)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' access type differs: baseline '%s' vs candidate '%s'."),
					InDirection, *BaselineVertex.VertexName.ToString(), *LexToString(BaselineVertex.AccessType), *LexToString(CandidateVertex->AccessType)));
			}

			CompareDefaultLiterals(BaselineVertex, *CandidateVertex, InDirection, OutMismatches);
		}

		// Any candidate vertex not on the baseline is an extra vertex (for example one a dynamic node added).
		for (const auto& CandidateVertex : InCandidate)
		{
			if (!InBaseline.Contains(CandidateVertex.VertexName))
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' exists on the candidate node but is missing from the baseline node."),
					InDirection, *CandidateVertex.VertexName.ToString()));
			}
		}
	}

	// Compares the full input and output vertex interfaces of two nodes. Returns true when the interfaces match, and
	// otherwise fills OutMismatches with a description of every difference.
	bool NodeVertexInterfacesMatch(const INode& InBaselineNode, const INode& InCandidateNode, TArray<FString>& OutMismatches)
	{
		const FVertexInterface& BaselineInterface = InBaselineNode.GetVertexInterface();
		const FVertexInterface& CandidateInterface = InCandidateNode.GetVertexInterface();

		CompareVertexInterfaces(BaselineInterface.GetInputInterface(), CandidateInterface.GetInputInterface(), TEXT("Input"), OutMismatches);
		CompareVertexInterfaces(BaselineInterface.GetOutputInterface(), CandidateInterface.GetOutputInterface(), TEXT("Output"), OutMismatches);

		return OutMismatches.Num() == 0;
	}

	// Builds and compares both nodes, using providers to allow easy swapping
	bool ExpectMatchingNodeVertexInterfaces(FAutomationTestBase& InTest, const FNodeProvider& InBaselineProvider, const FNodeProvider& InCandidateProvider)
	{
		// A native provider has already logged which key failed to resolve or build, so these only have to catch a null.
		TUniquePtr<INode> BaselineNode = InBaselineProvider();
		TUniquePtr<INode> CandidateNode = InCandidateProvider();

		if (!InTest.TestNotNull(TEXT("Created baseline node from provider"), BaselineNode.Get())
			|| !InTest.TestNotNull(TEXT("Created candidate node from provider"), CandidateNode.Get()))
		{
			return false;
		}

		TArray<FString> Mismatches;
		if (!NodeVertexInterfacesMatch(*BaselineNode, *CandidateNode, Mismatches))
		{
			for (const FString& Mismatch : Mismatches)
			{
				InTest.AddError(Mismatch);
			}
			return false;
		}

		return true;
	}
}

// Iterates over equivalence cases to compare that two nodes have identical input and output nodes. Current test compares the same two nodes
// but is ready to swap out to new dynamic nodes when needed
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundNodeVertexInterfaceTests, "Audio.Metasound.Nodes.VertexInterfaceTests.TestVertexInterface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundNodeVertexInterfaceTests::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const TArray<FNodeEquivalenceCase>& Cases = GetEquivalenceCases();

	for (const FNodeEquivalenceCase& Case : Cases)
	{
		// Create the nodes to evaluate
		const FNodeProvider BaselineProvider = MakeNativeNodeProvider(*this, Case.OldNode);

		// The swappable slot: replace this provider with a dynamic node builder to run the same comparison against it.
		const FNodeProvider CandidateProvider = MakeNativeNodeProvider(*this, Case.NewNode);

		TestTrue(FString::Printf(TEXT("%s: old and new node vertex are equivalent"), Case.Description), ExpectMatchingNodeVertexInterfaces(*this, BaselineProvider, CandidateProvider));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
