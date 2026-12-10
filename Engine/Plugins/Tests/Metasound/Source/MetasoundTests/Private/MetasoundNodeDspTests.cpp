// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Containers/Array.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeDocumentTestUtils.h"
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
// version or resolved to the highest registered one, run through NodesAreEquivalent as its own sub-test. A row whose
// replacement has landed compares against it configured to the shape the old registration covered, and a row still waiting on
// one is the same node on both sides.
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

	// Skipped rather than failed, since a project need not have the plugin carrying the replacement.
	if (!IsNodeClassRegistered(Case.NewNode))
	{
		AddWarning(FString::Printf(TEXT("%s: nothing is registered for the replacement '%s', so there is nothing to compare against. Check that its plugin is loaded and that the case names the class the node actually registers."),
			*Case.Description, *Case.NewNode.ClassName.ToString()));

		return true;
	}

	const FOperatorSettings& Settings = GetTestOperatorSettings();

	TUniquePtr<INode> OldNode = CreateNativeNode(*this, Case.OldNode);
	TUniquePtr<INode> NewNode = CreateNativeNode(*this, Case.NewNode);
	if (!OldNode.IsValid() || !NewNode.IsValid())
	{
		// CreateNativeNode already logged which key failed to resolve or build.
		return false;
	}

	// The case's pinned inputs first, then for a generated sine one audio input bound to a known waveform rather than noise.
	// Fuzz stays on regardless: the harness skips every vertex the initializer bound and drives the rest, buffers included.
	TestTrue(FString::Printf(TEXT("%s: old and new nodes are equivalent"), *Case.Description),
		NodesAreEquivalent(*this, *OldNode, *NewNode, Settings, Case.Tolerance, ComparisonNumBlocks, EInputFuzzMode::Random, MakeCaseInputInitializer(Case, Settings), Case.VertexRemap));

	return true;
}

#if WITH_EDITORONLY_DATA
// Migration symmetry: a document containing the node must behave identically before and after the registered update transform
// rewrites it. The transform is called directly, since node config updates do not auto-apply. Values go through the same
// NodesAreEquivalent the sweep above uses, since a graph built from a document is itself an INode, with the case's pinned inputs
// held and everything else fuzzed. The node's own pins are checked separately, because the rewrite never touches the promoted
// graph input and output nodes that make up the graph interface.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMetasoundNodeMigrationSymmetryTest, "Audio.Metasound.Nodes.DSPTests.MigrationSymmetry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FMetasoundNodeMigrationSymmetryTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TArray<MetasoundNodeTestsPrivate::FNodeEquivalenceCase>& Cases = MetasoundNodeTestsPrivate::GetEquivalenceCases();
	for (int32 Index = 0; Index < Cases.Num(); ++Index)
	{
		OutBeautifiedNames.Add(Cases[Index].Description);
		OutTestCommands.Add(FString::FromInt(Index));
	}
}

bool FMetasoundNodeMigrationSymmetryTest::RunTest(const FString& InParameters)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;
	using namespace MetasoundNodeTestsPrivate;

	// Exact comparison. The row's Tolerance is for FMetasoundNodeEquivalenceTest, where it can be loosened for cross-platform runs.
	constexpr float MigrationTolerance = 0.f;

	const TArray<FNodeEquivalenceCase>& Cases = GetEquivalenceCases();
	const int32 Index = FCString::Atoi(*InParameters);
	if (!Cases.IsValidIndex(Index))
	{
		AddError(FString::Printf(TEXT("Unknown migration case %s"), *InParameters));

		return false;
	}
	const FNodeEquivalenceCase& Case = Cases[Index];

	// Only the pre-migration half of the pair matters here, since the registered update decides what it becomes.
	const FNodeUnderTest& OldNode = Case.OldNode;

	// A row that resolves by highest version cannot drive this test, because that lookup drops deprecated classes.
	if (!OldNode.Version.IsSet())
	{
		AddWarning(FString::Printf(TEXT("%s: migration symmetry needs a pinned version, this row resolves by highest version"), *Case.Description));

		return true;
	}

	// Checked before the transform lookup, so a class that has moved or been removed reports this error instead of the clean skip below.
	if (!IsNodeClassRegistered(OldNode))
	{
		AddError(FString::Printf(TEXT("%s: the pre-migration class is not registered, so no control document can be authored. Update this test to depend on wherever the legacy node now lives."), *Case.Description));

		return false;
	}

	// If no transform is registered, skip the case rather than failing it.
	const FNodeClassRegistryKey MigrationTarget = FindNodeUpdateTarget(OldNode);
	if (!MigrationTarget.IsValid())
	{
		AddInfo(FString::Printf(TEXT("%s: no node update transform is registered for this class, skipping migration symmetry until one lands"), *Case.Description));

		return true;
	}

	const FOperatorSettings& Settings = GetTestOperatorSettings();

	// The control: the document as authored and the graph built from it, before the update touches either.
	FSingleNodeGraph NodeGraph = BuildSingleNodeGraph(*this, OldNode);
	if (!NodeGraph.IsValid())
	{
		// BuildSingleNodeGraph already logged the step that failed.
		return false;
	}

	// What the node exposes and reads before the rewrite. The pin checks below compare against this, since the graph's own
	// interface cannot show a migration dropping a pin.
	const TArray<FNodePinSummary> PinsBeforeMigration = GetNodePins(*this, NodeGraph.Document);
	if (!TestTrue(FString::Printf(TEXT("%s: the control node exposes pins to compare"), *Case.Description), !PinsBeforeMigration.IsEmpty()))
	{
		return false;
	}

	// Rewrites the document in place. A false return means nothing migrated, we return here when nothing migrated otherwise the comparison below would pass trivially.
	if (!ApplyNodeUpdate(*this, NodeGraph.Document))
	{
		// ApplyNodeUpdate already logged why.
		return false;
	}

	// Read back off the node, so a rewrite that landed on the wrong class is caught here rather than as a value mismatch below.
	const FNodeClassRegistryKey MigratedKey = GetNodeClassKey(NodeGraph.Document);
	if (!(MigratedKey == MigrationTarget))
	{
		AddError(FString::Printf(TEXT("%s: the registered migration targets %s but the update left the document holding %s"),
			*Case.Description, *MigrationTarget.ToString(), *MigratedKey.ToString()));

		return false;
	}

	// Checked before the values below, which cannot see a dropped connection. The remap covers pins the rewrite had to rename.
	if (!NodePinsArePreserved(*this, NodeGraph.Document, PinsBeforeMigration, Case.VertexRemap))
	{
		return false;
	}

	const TUniquePtr<FFrontendGraph> GraphAfter = CreateGraphFromDocument(*this, NodeGraph.Document);
	if (!GraphAfter.IsValid())
	{
		return false;
	}

	// The case's pinned inputs are honored so a node with a random default renders the same on both sides. Every other pin is
	// registry-fuzzed, and both graphs replay the identical set.
	TestTrue(FString::Printf(TEXT("%s: the migrated document renders identically to the control"), *Case.Description),
		NodesAreEquivalent(*this, *NodeGraph.Graph, *GraphAfter, Settings, MigrationTolerance, ComparisonNumBlocks, EInputFuzzMode::Random, MakePinnedInputInitializer(Case)));

	return true;
}
#endif // WITH_EDITORONLY_DATA

#endif // WITH_DEV_AUTOMATION_TESTS
