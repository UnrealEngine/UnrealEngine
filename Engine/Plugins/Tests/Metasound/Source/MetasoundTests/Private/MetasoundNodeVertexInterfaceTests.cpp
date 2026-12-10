// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeTestHarness.h"
#include "MetasoundVertex.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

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

	// Renders a baseline vertex for a mismatch message, naming the remap target when it differs.
	FString DescribeBaselineVertex(const FName& InBaselineName, const FName& InCandidateName)
	{
		return InBaselineName == InCandidateName
			? InBaselineName.ToString()
			: FString::Printf(TEXT("%s (remapped to %s)"), *InBaselineName.ToString(), *InCandidateName.ToString());
	}

	// Compares two nodes to ensure they have the same vertexes, along with each one matching the same types. A renamed vertex
	// is looked up through InVertexRemap.
	// Ignores subinterfaces and variants
	template<typename VertexInterfaceType>
	void CompareVertexInterfaces(const VertexInterfaceType& InBaseline, const VertexInterfaceType& InCandidate, const TCHAR* InDirection,
		const TMap<FName, FName>& InVertexRemap, TArray<FString>& OutMismatches)
	{
		// Every baseline vertex must exist on the candidate, under its remapped name, with a matching type and access.
		TSet<FName> ExpectedCandidateNames;
		for (const auto& BaselineVertex : InBaseline)
		{
			const FName* RemappedName = InVertexRemap.Find(BaselineVertex.VertexName);
			const FName CandidateName = RemappedName ? *RemappedName : BaselineVertex.VertexName;
			const FString BaselineDescription = DescribeBaselineVertex(BaselineVertex.VertexName, CandidateName);
			ExpectedCandidateNames.Add(CandidateName);

			const auto* CandidateVertex = InCandidate.Find(CandidateName);
			if (CandidateVertex == nullptr)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' exists on the baseline node but is missing from the candidate node."),
					InDirection, *BaselineDescription));
				continue;
			}

			if (BaselineVertex.DataTypeName != CandidateVertex->DataTypeName)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' data type differs: baseline '%s' vs candidate '%s'."),
					InDirection, *BaselineDescription, *BaselineVertex.DataTypeName.ToString(), *CandidateVertex->DataTypeName.ToString()));
			}

			if (BaselineVertex.AccessType != CandidateVertex->AccessType)
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' access type differs: baseline '%s' vs candidate '%s'."),
					InDirection, *BaselineDescription, *LexToString(BaselineVertex.AccessType), *LexToString(CandidateVertex->AccessType)));
			}

			CompareDefaultLiterals(BaselineVertex, *CandidateVertex, InDirection, OutMismatches);
		}

		// Any candidate vertex no baseline vertex maps onto is extra (for example one a dynamic node added).
		for (const auto& CandidateVertex : InCandidate)
		{
			if (!ExpectedCandidateNames.Contains(CandidateVertex.VertexName))
			{
				OutMismatches.Add(FString::Printf(TEXT("%s vertex '%s' exists on the candidate node but is missing from the baseline node."),
					InDirection, *CandidateVertex.VertexName.ToString()));
			}
		}
	}

	// Compares the full input and output vertex interfaces of two nodes. Returns true when the interfaces match, and
	// otherwise fills OutMismatches with a description of every difference.
	bool NodeVertexInterfacesMatch(const INode& InBaselineNode, const INode& InCandidateNode, const FNodeVertexRemap& InVertexRemap, TArray<FString>& OutMismatches)
	{
		const FVertexInterface& BaselineInterface = InBaselineNode.GetVertexInterface();
		const FVertexInterface& CandidateInterface = InCandidateNode.GetVertexInterface();

		CompareVertexInterfaces(BaselineInterface.GetInputInterface(), CandidateInterface.GetInputInterface(), TEXT("Input"), InVertexRemap.Inputs, OutMismatches);
		CompareVertexInterfaces(BaselineInterface.GetOutputInterface(), CandidateInterface.GetOutputInterface(), TEXT("Output"), InVertexRemap.Outputs, OutMismatches);

		return OutMismatches.Num() == 0;
	}

	// Builds and compares both nodes, using providers to allow easy swapping
	bool ExpectMatchingNodeVertexInterfaces(FAutomationTestBase& InTest, const FNodeProvider& InBaselineProvider, const FNodeProvider& InCandidateProvider,
		const FNodeVertexRemap& InVertexRemap)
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
		if (!NodeVertexInterfacesMatch(*BaselineNode, *CandidateNode, InVertexRemap, Mismatches))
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
		// Skipped rather than failed, since a project need not have the plugin carrying the replacement.
		if (!IsNodeClassRegistered(Case.NewNode))
		{
			AddWarning(FString::Printf(TEXT("%s: nothing is registered for the replacement '%s', so there is no interface to compare against. Check that its plugin is loaded and that the case names the class the node actually registers."),
				*Case.Description, *Case.NewNode.ClassName.ToString()));

			continue;
		}

		// Create the nodes to evaluate
		const FNodeProvider BaselineProvider = MakeNativeNodeProvider(*this, Case.OldNode);

		// The swappable slot: replace this provider with a dynamic node builder to run the same comparison against it.
		const FNodeProvider CandidateProvider = MakeNativeNodeProvider(*this, Case.NewNode);

		TestTrue(FString::Printf(TEXT("%s: old and new node vertex are equivalent"), *Case.Description),
			ExpectMatchingNodeVertexInterfaces(*this, BaselineProvider, CandidateProvider, Case.VertexRemap));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
