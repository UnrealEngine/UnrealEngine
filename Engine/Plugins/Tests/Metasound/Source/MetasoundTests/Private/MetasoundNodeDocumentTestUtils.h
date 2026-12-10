// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundNodeDspTestUtils.h"
#include "Misc/Guid.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

class FAutomationTestBase;
class UMetaSoundPatchBuilder;
struct FMetaSoundFrontendDocumentBuilder;
struct FMetaSoundFrontendNodeConfiguration;
struct FMetasoundFrontendDocument;

// Wraps a node in a minimal document so the same tests that drive one operator can drive a built graph. This is the level that
// migration needs, since it acts on a document rather than on a registry node.
namespace MetasoundNodeTestsPrivate
{
	// A patch holding one instance of the node under test with every one of its pins promoted to a graph pin, so the built
	// graph's vertex interface mirrors the node's. Owns the builder UObject, which is what keeps the document alive.
	struct FSingleNodeDocument
	{
		TStrongObjectPtr<UMetaSoundPatchBuilder> Builder;
		FGuid NodeID;

		bool IsValid() const { return Builder.IsValid() && NodeID.IsValid(); }

		// The document builder behind the patch, for mutating the document after it is built. ApplyNodeUpdate runs its transform
		// through this.
		FMetaSoundFrontendDocumentBuilder& GetDocumentBuilder();

		// The read-only view of the document.
		const FMetaSoundFrontendDocumentBuilder& GetConstDocumentBuilder() const;

		const FMetasoundFrontendDocument& GetDocument() const;
	};

	// Builds a patch containing one instance of InNode with all of its pins exposed as graph pins. InNodeConfiguration, when set,
	// is applied before the pins are read, so a configurable node has resolved its variant type by the time its interface is walked.
	FSingleNodeDocument BuildSingleNodeDocument(FAutomationTestBase& InTest, const FNodeUnderTest& InNode,
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> InNodeConfiguration = {});

	// Builds the concrete graph from InDocument. FFrontendGraph is an INode, so the result goes straight into PrepareOperator and
	// every other harness helper that takes a node.
	TUniquePtr<Metasound::FFrontendGraph> CreateGraphFromDocument(FAutomationTestBase& InTest, const FSingleNodeDocument& InDocument);

	// The graph a test renders plus the document it came from. The graph is what runs, and the document keeps it alive and is what
	// a transform rewrites.
	struct FSingleNodeGraph
	{
		FSingleNodeDocument Document;
		TUniquePtr<Metasound::FFrontendGraph> Graph;

		bool IsValid() const { return Document.IsValid() && Graph.IsValid(); }
	};

	// Builds the minimal document for InNode and the graph from it in one step. InNodeConfiguration is applied before the pins are
	// read, as in BuildSingleNodeDocument. Adds a test error naming the step that failed, so a caller only has to check IsValid.
	FSingleNodeGraph BuildSingleNodeGraph(FAutomationTestBase& InTest, const FNodeUnderTest& InNode,
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> InNodeConfiguration = {});

	// The registry key of the class InDocument's node currently references, read back from the document rather than from whatever
	// was asked for. States what a transform actually rewrote the node into. Invalid if the node is gone.
	Metasound::Frontend::FNodeClassRegistryKey GetNodeClassKey(const FSingleNodeDocument& InDocument);

	// One pin of the node under test: what it is named, the type it carries, and whether it is still wired to its graph pin.
	struct FNodePinSummary
	{
		FName Name;
		FName DataTypeName;
		bool bIsInput = false;
		bool bIsConnected = false;
	};

	// The current pins of InDocument's node, inputs then outputs. Captured before a transform runs so the rewritten node can be
	// checked against it afterwards.
	TArray<FNodePinSummary> GetNodePins(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument);

	// Checks the node still exposes every pin in InExpectedPins, at the same type and still connected. A rewrite that renames a pin
	// drops the connection rather than failing, and an unconnected pin reads its default on both sides, which would pass silently.
	// InVertexRemap says where a pin the rewrite renamed is expected to have landed.
	bool NodePinsArePreserved(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument, const TArray<FNodePinSummary>& InExpectedPins,
		const FNodeVertexRemap& InVertexRemap = {});

#if WITH_EDITORONLY_DATA
	// Applies the update transform registered for InDocument's node in place, calling it directly since node config updates do
	// not auto-apply. Returns whether a transform was found and applied.
	bool ApplyNodeUpdate(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument);

	// The class the registered update transform rewrites InNode's class into, whether or not autoupdate would apply it.
	// Invalid when nothing is registered for it.
	Metasound::Frontend::FNodeClassRegistryKey FindNodeUpdateTarget(const FNodeUnderTest& InNode);
#endif // WITH_EDITORONLY_DATA
}

#endif // WITH_DEV_AUTOMATION_TESTS
