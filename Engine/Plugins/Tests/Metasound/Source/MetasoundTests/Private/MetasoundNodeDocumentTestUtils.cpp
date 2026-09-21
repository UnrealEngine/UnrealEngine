// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundNodeDocumentTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_EDITORONLY_DATA
#include "MetasoundFrontendNodeUpdateTransform.h"
#include "MetasoundFrontendTransform.h"
#endif // WITH_EDITORONLY_DATA

namespace MetasoundNodeTestsPrivate
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	namespace DocumentInternal
	{
		// Names the patch and the transient asset path the graph is built under. Only ever seen in build logs and errors.
		const FName TestDocumentName = "MetasoundNodeTestDocument";

		// Promotes one of the node's input pins to a graph input and connects it, so the graph exposes the pin for a test to drive.
		bool ExposeNodeInput(FAutomationTestBase& InTest, UMetaSoundPatchBuilder& InBuilder, const FMetaSoundBuilderNodeInputHandle& InPin)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

			FName PinName;
			FName PinDataType;
			InBuilder.GetNodeInputData(InPin, PinName, PinDataType, Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(TEXT("Could not read the name and data type of a node input pin"));

				return false;
			}

			// A constructor pin needs a constructor graph input, otherwise the connection is rejected on access type.
			const bool bIsConstructorInput = InBuilder.GetNodeInputIsConstructorPin(InPin);

			// The graph input default overrides the pin's, so carry the pin's across or every promoted pin starts at the data type
			// default instead of the node's (Clamp's Max of 1.0 becomes 0.0).
			EMetaSoundBuilderResult PinDefaultResult = EMetaSoundBuilderResult::Failed;
			FMetasoundFrontendLiteral PinDefault = InBuilder.GetNodeInputClassDefault(InPin, PinDefaultResult);

			// A pin added by a node configuration rather than declared by the class has no class default to read, and its graph input
			// starts at the data type default.
			if (PinDefaultResult != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddInfo(FString::Printf(TEXT("Pin '%s' of type '%s' has no class input default, so its graph input starts at the data type default"),
					*PinName.ToString(), *PinDataType.ToString()));
			}

			// Reusing the PinName for the graph input name is what lets BindAudioSignal(Signal, ..., TEXT("Input")) drive an isolated
			// Abs operator and a graph wrapping one identically.
			const FMetaSoundBuilderNodeOutputHandle GraphInput = InBuilder.AddGraphInputNode(PinName, PinDataType, MoveTemp(PinDefault), Result, bIsConstructorInput);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(FString::Printf(TEXT("Could not add a graph input for pin '%s' of type '%s'"), *PinName.ToString(), *PinDataType.ToString()));

				return false;
			}

			InBuilder.ConnectNodes(GraphInput, InPin, Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(FString::Printf(TEXT("Could not connect the graph input for pin '%s' of type '%s'"), *PinName.ToString(), *PinDataType.ToString()));

				return false;
			}

			return true;
		}

		// Promotes one of the node's output pins to a graph output and connects it, so the rendered value is readable from the
		// graph operator's output vertex data.
		bool ExposeNodeOutput(FAutomationTestBase& InTest, UMetaSoundPatchBuilder& InBuilder, const FMetaSoundBuilderNodeOutputHandle& InPin)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

			FName PinName;
			FName PinDataType;
			InBuilder.GetNodeOutputData(InPin, PinName, PinDataType, Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(TEXT("Could not read the name and data type of a node output pin"));

				return false;
			}

			// A constructor pin needs a constructor graph output, otherwise the connection is rejected on access type.
			const bool bIsConstructorOutput = InBuilder.GetNodeOutputIsConstructorPin(InPin);

			// Reusing the PinName for the graph output name is what lets a test read the result back under the node's own vertex
			// name, so FindDataReference(TEXT("Value")) works the same on a graph as on an isolated operator.
			const FMetaSoundBuilderNodeInputHandle GraphOutput = InBuilder.AddGraphOutputNode(PinName, PinDataType, FMetasoundFrontendLiteral{}, Result, bIsConstructorOutput);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(FString::Printf(TEXT("Could not add a graph output for pin '%s' of type '%s'"), *PinName.ToString(), *PinDataType.ToString()));

				return false;
			}

			InBuilder.ConnectNodes(InPin, GraphOutput, Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(FString::Printf(TEXT("Could not connect the graph output for pin '%s' of type '%s'"), *PinName.ToString(), *PinDataType.ToString()));

				return false;
			}

			return true;
		}

		// The configuration that resolves InNode to one shape. From the registry, since the builder drops one of any other type.
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> MakeNodeConfiguration(FAutomationTestBase& InTest,
			const FNodeClassRegistryKey& InKey, const FNodeUnderTest& InNode)
		{
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(InKey);

			FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration = Configuration.IsValid()
				? Configuration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>()
				: nullptr;

			if (!DynamicConfiguration)
			{
				InTest.AddError(FString::Printf(TEXT("%s does not register a dynamic interface node configuration, so its variants and sub-interfaces cannot be selected"), *InKey.ToString()));

				return {};
			}

			DynamicConfiguration->VariantSelections = InNode.VariantSelections;
			DynamicConfiguration->SubInterfaceCounts = InNode.SubInterfaceCounts;

			return Configuration;
		}
	}

	FMetaSoundFrontendDocumentBuilder& FSingleNodeDocument::GetDocumentBuilder()
	{
		check(Builder.IsValid());

		return Builder->GetBuilder();
	}

	const FMetaSoundFrontendDocumentBuilder& FSingleNodeDocument::GetConstDocumentBuilder() const
	{
		check(Builder.IsValid());

		return Builder->GetConstBuilder();
	}

	const FMetasoundFrontendDocument& FSingleNodeDocument::GetDocument() const
	{
		return GetConstDocumentBuilder().GetConstDocumentChecked();
	}

	FSingleNodeDocument BuildSingleNodeDocument(FAutomationTestBase& InTest, const FNodeUnderTest& InNode,
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> InNodeConfiguration)
	{
		FSingleNodeDocument Document;

		// Resolve through the same path CreateNativeNode uses, so a document case and an isolated operator case agree on which
		// registration they mean and the report records the version that actually ran.
		const FNodeClassRegistryKey Key = ResolveNodeKey(InNode);
		if (!Key.IsValid())
		{
			InTest.AddError(FString::Printf(TEXT("No node class registered for '%s' at %s"), *InNode.ClassName.ToString(),
				InNode.Version.IsSet() ? TEXT("the requested version") : TEXT("any non-deprecated version")));

			return Document;
		}

		InTest.AddInfo(FString::Printf(TEXT("Resolved '%s' to %s"), *InNode.ClassName.ToString(), *Key.ToString()));

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

		UMetaSoundPatchBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(DocumentInternal::TestDocumentName, Result);
		if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
		{
			InTest.AddError(TEXT("Could not create a patch builder for the node under test"));

			return Document;
		}
		Document.Builder.Reset(Builder);

		// Resolves the highest registered minor for the major version, not Key's minor.
		const FMetaSoundNodeHandle NodeHandle = Builder->AddNodeByClassName(Key.ClassName, Result, Key.Version.Major);
		if (!NodeHandle.IsSet() || Result != EMetaSoundBuilderResult::Succeeded)
		{
			InTest.AddError(FString::Printf(TEXT("Could not add %s to the test document"), *Key.ToString()));
			Document.Builder.Reset();

			return Document;
		}
		Document.NodeID = NodeHandle.NodeID;

		// Read back what was authored, since AddNodeByClassName would otherwise substitute a newer minor version in silence.
		const FNodeClassRegistryKey AuthoredKey = GetNodeClassKey(Document);
		if (AuthoredKey.Version != Key.Version)
		{
			InTest.AddError(FString::Printf(TEXT("Asked for %s but the document holds %s. Only the highest registered minor version of a major version can be authored, so point this case at that one."),
				*Key.ToString(), AuthoredKey.IsValid() ? *AuthoredKey.ToString() : TEXT("no matching class")));
			Document.Builder.Reset();

			return Document;
		}

		// Fall back to a configuration built from the node's own variant selections and counts.
		if (!InNodeConfiguration.IsValid() && InNode.IsConfigured())
		{
			InNodeConfiguration = DocumentInternal::MakeNodeConfiguration(InTest, Key, InNode);
			if (!InNodeConfiguration.IsValid())
			{
				// MakeNodeConfiguration already logged why the class could not carry one.
				Document.Builder.Reset();

				return Document;
			}
		}

		// Configuration first: it changes the pin set, so the walk below has to see the resolved interface rather than the
		// registered class's default one.
		if (InNodeConfiguration.IsValid())
		{
			if (!Builder->GetBuilder().SetNodeConfiguration(Document.NodeID, MoveTemp(InNodeConfiguration)))
			{
				InTest.AddError(FString::Printf(TEXT("Could not apply the node configuration to %s"), *Key.ToString()));
				Document.Builder.Reset();

				return Document;
			}
		}

		// Expose every pin, not just the audio ones, so the graph's vertex interface mirrors the node's. That is what lets the
		// harness fill and fuzz the same pins here that it drives on an isolated operator.
		const TArray<FMetaSoundBuilderNodeInputHandle> InputPins = Builder->FindNodeInputs(NodeHandle, Result);
		for (const FMetaSoundBuilderNodeInputHandle& Pin : InputPins)
		{
			if (!DocumentInternal::ExposeNodeInput(InTest, *Builder, Pin))
			{
				Document.Builder.Reset();

				return Document;
			}
		}

		const TArray<FMetaSoundBuilderNodeOutputHandle> OutputPins = Builder->FindNodeOutputs(NodeHandle, Result);
		for (const FMetaSoundBuilderNodeOutputHandle& Pin : OutputPins)
		{
			if (!DocumentInternal::ExposeNodeOutput(InTest, *Builder, Pin))
			{
				Document.Builder.Reset();

				return Document;
			}
		}

		return Document;
	}

	TUniquePtr<FFrontendGraph> CreateGraphFromDocument(FAutomationTestBase& InTest, const FSingleNodeDocument& InDocument)
	{
		if (!InDocument.IsValid())
		{
			InTest.AddError(TEXT("Cannot build a graph from an invalid test document"));

			return TUniquePtr<FFrontendGraph>();
		}

		UPackage* TransientPackage = GetTransientPackage();
		check(TransientPackage);
		const FTopLevelAssetPath AssetPath(TransientPackage->GetFName(), DocumentInternal::TestDocumentName);

		TUniquePtr<FFrontendGraph> Graph = FGraphBuilder::CreateGraph(InDocument.GetDocument(), AssetPath);
		if (!Graph.IsValid())
		{
			InTest.AddError(TEXT("Could not build a graph from the test document"));
		}

		return Graph;
	}

	FSingleNodeGraph BuildSingleNodeGraph(FAutomationTestBase& InTest, const FNodeUnderTest& InNode,
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> InNodeConfiguration)
	{
		FSingleNodeGraph NodeGraph;

		NodeGraph.Document = BuildSingleNodeDocument(InTest, InNode, MoveTemp(InNodeConfiguration));
		if (!NodeGraph.Document.IsValid())
		{
			// BuildSingleNodeDocument already logged the step that failed.
			return NodeGraph;
		}

		NodeGraph.Graph = CreateGraphFromDocument(InTest, NodeGraph.Document);

		return NodeGraph;
	}

	FNodeClassRegistryKey GetNodeClassKey(const FSingleNodeDocument& InDocument)
	{
		if (!InDocument.IsValid())
		{
			return FNodeClassRegistryKey::GetInvalid();
		}

		const FMetaSoundFrontendDocumentBuilder& ConstBuilder = InDocument.GetConstDocumentBuilder();
		const FMetasoundFrontendNode* Node = ConstBuilder.FindNode(InDocument.NodeID);
		const FMetasoundFrontendClass* NodeClass = Node ? ConstBuilder.FindDependency(Node->ClassID) : nullptr;
		if (!NodeClass)
		{
			return FNodeClassRegistryKey::GetInvalid();
		}

		return FNodeClassRegistryKey{ NodeClass->Metadata };
	}

	TArray<FNodePinSummary> GetNodePins(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument)
	{
		TArray<FNodePinSummary> Pins;

		if (!InDocument.IsValid())
		{
			InTest.AddError(TEXT("Cannot read the pins of an invalid test document"));

			return Pins;
		}

		UMetaSoundPatchBuilder& Builder = *InDocument.Builder;
		const FMetaSoundFrontendDocumentBuilder& ConstBuilder = InDocument.GetConstDocumentBuilder();
		const FMetaSoundNodeHandle NodeHandle{ InDocument.NodeID };

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

		const TArray<FMetaSoundBuilderNodeInputHandle> InputPins = Builder.FindNodeInputs(NodeHandle, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			InTest.AddError(TEXT("Could not read the input pins of the node under test"));

			return TArray<FNodePinSummary>();
		}

		for (const FMetaSoundBuilderNodeInputHandle& Pin : InputPins)
		{
			FNodePinSummary Summary;
			Summary.bIsInput = true;
			Summary.bIsConnected = ConstBuilder.IsNodeInputConnected(Pin.NodeID, Pin.VertexID);

			EMetaSoundBuilderResult PinResult = EMetaSoundBuilderResult::Failed;
			Builder.GetNodeInputData(Pin, Summary.Name, Summary.DataTypeName, PinResult);
			if (PinResult != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(TEXT("Could not read the name and data type of a node input pin"));

				return TArray<FNodePinSummary>();
			}

			Pins.Add(Summary);
		}

		const TArray<FMetaSoundBuilderNodeOutputHandle> OutputPins = Builder.FindNodeOutputs(NodeHandle, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			InTest.AddError(TEXT("Could not read the output pins of the node under test"));

			return TArray<FNodePinSummary>();
		}

		for (const FMetaSoundBuilderNodeOutputHandle& Pin : OutputPins)
		{
			FNodePinSummary Summary;
			Summary.bIsConnected = ConstBuilder.IsNodeOutputConnected(Pin.NodeID, Pin.VertexID);

			EMetaSoundBuilderResult PinResult = EMetaSoundBuilderResult::Failed;
			Builder.GetNodeOutputData(Pin, Summary.Name, Summary.DataTypeName, PinResult);
			if (PinResult != EMetaSoundBuilderResult::Succeeded)
			{
				InTest.AddError(TEXT("Could not read the name and data type of a node output pin"));

				return TArray<FNodePinSummary>();
			}

			Pins.Add(Summary);
		}

		return Pins;
	}

	bool NodePinsArePreserved(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument, const TArray<FNodePinSummary>& InExpectedPins,
		const FNodeVertexRemap& InVertexRemap)
	{
		const TArray<FNodePinSummary> CurrentPins = GetNodePins(InTest, InDocument);
		if (CurrentPins.IsEmpty())
		{
			// GetNodePins already logged why it could not read them.
			return false;
		}

		bool bAllPreserved = true;

		for (const FNodePinSummary& Expected : InExpectedPins)
		{
			const TCHAR* Direction = Expected.bIsInput ? TEXT("input") : TEXT("output");

			// A count-variance rewrite cannot keep the old pin names, so look where the remap says the pin landed.
			const FName ExpectedName = Expected.bIsInput ? InVertexRemap.MapInput(Expected.Name) : InVertexRemap.MapOutput(Expected.Name);
			const FString ExpectedDescription = ExpectedName == Expected.Name
				? Expected.Name.ToString()
				: FString::Printf(TEXT("%s (remapped to %s)"), *Expected.Name.ToString(), *ExpectedName.ToString());

			const FNodePinSummary* Current = CurrentPins.FindByPredicate([&Expected, &ExpectedName](const FNodePinSummary& InPin)
				{ return InPin.bIsInput == Expected.bIsInput && InPin.Name == ExpectedName; });

			if (!Current)
			{
				InTest.AddError(FString::Printf(TEXT("The rewritten node no longer exposes %s pin '%s'"), Direction, *ExpectedDescription));
				bAllPreserved = false;

				continue;
			}

			if (Current->DataTypeName != Expected.DataTypeName)
			{
				InTest.AddError(FString::Printf(TEXT("The %s pin '%s' changed data type from '%s' to '%s'"), Direction,
					*ExpectedDescription, *Expected.DataTypeName.ToString(), *Current->DataTypeName.ToString()));
				bAllPreserved = false;
			}

			if (Expected.bIsConnected && !Current->bIsConnected)
			{
				InTest.AddError(FString::Printf(TEXT("The %s pin '%s' lost its graph connection, so it reads its default rather than the value under test"),
					Direction, *ExpectedDescription));
				bAllPreserved = false;
			}
		}

		return bAllPreserved;
	}

#if WITH_EDITORONLY_DATA
	bool ApplyAutoUpdate(FAutomationTestBase& InTest, FSingleNodeDocument& InDocument)
	{
		if (!InDocument.IsValid())
		{
			InTest.AddError(TEXT("Cannot run autoupdate on an invalid test document"));

			return false;
		}

		FAutoUpdateRootGraph AutoUpdate(DocumentInternal::TestDocumentName.ToString(), /*bLogWarningOnDroppedConnection*/ true);

		// Transform reports whether the document changed, not whether it succeeded. A genuine failure logs its own error, which the
		// automation framework turns into a test failure.
		const bool bDidUpdate = AutoUpdate.Transform(InDocument.GetDocumentBuilder());
		InTest.AddInfo(bDidUpdate
			? TEXT("Autoupdate modified the test document")
			: TEXT("Autoupdate made no changes to the test document"));

		return bDidUpdate;
	}

	FNodeClassRegistryKey FindAutoAppliedNodeUpdateTarget(const FNodeUnderTest& InNode)
	{
		const FNodeClassRegistryKey Key = ResolveNodeKey(InNode);
		if (!Key.IsValid())
		{
			return FNodeClassRegistryKey::GetInvalid();
		}

		const TSharedPtr<const FBaseNodeUpdateTransform> Transform = INodeClassRegistry::GetChecked().FindCustomNodeUpdateTransform(Key.ClassName, Key.Version.Major);

		// A transform that does not opt in is left for a commandlet to drive, so autoupdate never applies it.
		if (!Transform.IsValid() || !Transform->ShouldAutoApply())
		{
			return FNodeClassRegistryKey::GetInvalid();
		}

		return Transform->GetNewNodeClassKey();
	}
#endif // WITH_EDITORONLY_DATA
}

#endif // WITH_DEV_AUTOMATION_TESTS
