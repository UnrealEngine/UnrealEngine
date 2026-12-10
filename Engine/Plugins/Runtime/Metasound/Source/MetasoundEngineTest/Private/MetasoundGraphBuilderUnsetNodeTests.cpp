// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include <atomic>

#include "CoreGlobals.h"
#include "HAL/PlatformTLS.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Logging/StructuredLog.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundGenerator.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "Misc/FeedbackContext.h"
#include "Misc/StringBuilder.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"

// Covers how FGraphBuilder::CreateGraph treats a node with an unset vertex. The frontend graph omits the node and every edge to it.
// A Display line is logged only when an edge touches the node, and the rest of the graph builds and runs.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::GraphBuilderUnsetNodeTests
{
	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	struct FLoggedLine
	{
		ELogVerbosity::Type Verbosity = ELogVerbosity::NoLogging;
		FString Message;
	};

	// Records every line at Display or above the capturing thread logs between Begin and End, at its logged verbosity. The automation
	// framework's filter lowers an expected message between GWarn and GLog. The capture sits in front of GWarn, so it sees an expected
	// message at its logged verbosity. It forwards every call to the GWarn it replaced.
	class FLogCaptureContext : public FFeedbackContext
	{
	public:
		// Never destroyed, so a thread that read GWarn while a capture was open can still call it after the capture ends.
		static FLogCaptureContext& Get()
		{
			static FLogCaptureContext Context;
			return Context;
		}

		void Begin()
		{
			Lines.Reset();
			Destination.store(GWarn);
			CapturingThreadID.store(FPlatformTLS::GetCurrentThreadId());
			GWarn = this;
		}

		TArray<FLoggedLine> End()
		{
			GWarn = Destination.load();
			CapturingThreadID.store(0);
			return MoveTemp(Lines);
		}

		virtual void Serialize(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			Record(InMessage, InVerbosity, InCategory);
			Destination.load()->Serialize(InMessage, InVerbosity, InCategory);
		}

		virtual void Serialize(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory, double InTime) override
		{
			Record(InMessage, InVerbosity, InCategory);
			Destination.load()->Serialize(InMessage, InVerbosity, InCategory, InTime);
		}

		virtual void SerializeRecord(const UE::FLogRecord& InRecord) override
		{
			if (ShouldRecord(InRecord.GetVerbosity()))
			{
				TStringBuilder<512> Message;
				InRecord.FormatMessageTo(Message);
				Record(*Message, InRecord.GetVerbosity(), InRecord.GetCategoryName());
			}
			Destination.load()->SerializeRecord(InRecord);
		}

	private:
		bool ShouldRecord(ELogVerbosity::Type InVerbosity) const
		{
			const ELogVerbosity::Type Verbosity = static_cast<ELogVerbosity::Type>(InVerbosity & ELogVerbosity::VerbosityMask);
			const bool bIsDisplayOrAbove = (Verbosity != ELogVerbosity::NoLogging) && (Verbosity <= ELogVerbosity::Display);
			return bIsDisplayOrAbove && (FPlatformTLS::GetCurrentThreadId() == CapturingThreadID.load());
		}

		void Record(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory)
		{
			if (ShouldRecord(InVerbosity))
			{
				const ELogVerbosity::Type Verbosity = static_cast<ELogVerbosity::Type>(InVerbosity & ELogVerbosity::VerbosityMask);
				Lines.Add(FLoggedLine{ Verbosity, FString::Printf(TEXT("%s: %s"), *InCategory.ToString(), InMessage) });
			}
		}

		std::atomic<FFeedbackContext*> Destination = nullptr;
		std::atomic<uint32> CapturingThreadID = 0;

		// Written only by the capturing thread.
		TArray<FLoggedLine> Lines;
	};

	static FString DescribeLines(const TArray<FLoggedLine>& InLines)
	{
		FString Description;
		for (const FLoggedLine& Line : InLines)
		{
			Description += FString::Printf(TEXT("\n%s"), *Line.Message);
		}
		return Description;
	}

	// Owns a transient source builder with a mono output. Releases its document from the builder registry when it goes out of scope.
	class FScopedSourceBuilder
	{
	public:
		explicit FScopedSourceBuilder(FName InBuilderName)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundSourceBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(InBuilderName, OnPlay, OnFinished,
				AudioOuts, Result, EMetaSoundOutputAudioFormat::Mono, true);
			if (NewBuilder && (Result == EMetaSoundBuilderResult::Succeeded) && !AudioOuts.IsEmpty())
			{
				SourceBuilder = NewBuilder;
				ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
			}
		}

		~FScopedSourceBuilder()
		{
			if (SourceBuilder)
			{
				Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
			}
		}

		FScopedSourceBuilder(const FScopedSourceBuilder&) = delete;
		FScopedSourceBuilder& operator=(const FScopedSourceBuilder&) = delete;

		bool IsValid() const
		{
			return SourceBuilder != nullptr;
		}

		FMetaSoundFrontendDocumentBuilder& Get() const
		{
			check(SourceBuilder);
			return SourceBuilder->GetBuilder();
		}

		FMetaSoundBuilderNodeOutputHandle OnPlay;
		FMetaSoundBuilderNodeInputHandle OnFinished;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;

	private:
		UMetaSoundSourceBuilder* SourceBuilder = nullptr;
		FMetasoundFrontendClassName ClassName;
	};

	// Adds the edge if it is valid. Returns the edge, or an edge with no node IDs if it is invalid.
	static FMetasoundFrontendEdge AddValidEdge(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, const FGuid& InFromVertexID,
		const FGuid& InToNodeID, const FGuid& InToVertexID)
	{
		const FMetasoundFrontendEdge Edge{ InFromNodeID, InFromVertexID, InToNodeID, InToVertexID };
		if (InBuilder.IsValidEdge(Edge) != Frontend::EInvalidEdgeReason::None)
		{
			return FMetasoundFrontendEdge();
		}

		FMetasoundFrontendEdge NewEdge = Edge;
		InBuilder.AddEdge(MoveTemp(NewEdge));
		return Edge;
	}

	static FMetasoundFrontendEdge ConnectByName(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InToNodeID, FName InInputName)
	{
		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InFromNodeID, InOutputName);
		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InToNodeID, InInputName);
		if (!Output || !Input)
		{
			return FMetasoundFrontendEdge();
		}
		return AddValidEdge(InBuilder, InFromNodeID, Output->VertexID, InToNodeID, Input->VertexID);
	}

	// Adds a sine oscillator connected to the source's audio output. Returns the sine node's ID, or an invalid ID on failure.
	static FGuid AddSineToOutput(FScopedSourceBuilder& InSource)
	{
		FMetaSoundFrontendDocumentBuilder& Builder = InSource.Get();
		const FMetasoundFrontendNode* Sine = Builder.AddNodeByClassName(FMetasoundFrontendClassName{ "UE", "Sine", "Audio" }, 1);
		if (!Sine)
		{
			return FGuid();
		}

		const FGuid SineID = Sine->GetID();
		const FMetasoundFrontendVertex* AudioOutput = Builder.FindNodeOutput(SineID, "Audio");
		if (!AudioOutput)
		{
			return FGuid();
		}

		const FMetaSoundBuilderNodeInputHandle& AudioOut = InSource.AudioOuts[0];
		const FMetasoundFrontendEdge Edge = AddValidEdge(Builder, SineID, AudioOutput->VertexID, AudioOut.NodeID, AudioOut.VertexID);
		return Edge.FromNodeID.IsValid() ? SineID : FGuid();
	}

	// Adds the unset variant fixture node. With bInConnectTrigger, the source's OnPlay drives its trigger input. Returns the node's
	// ID, or an invalid ID on failure.
	static FGuid AddUnsetVariantNode(FScopedSourceBuilder& InSource, bool bInConnectTrigger)
	{
		using namespace NodeConfigDataTypeApiFixtures;

		FMetaSoundFrontendDocumentBuilder& Builder = InSource.Get();
		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::UnsetVariant), 1);
		if (!Node || !FindUnsetVertex(*Node))
		{
			return FGuid();
		}

		const FGuid NodeID = Node->GetID();
		if (bInConnectTrigger)
		{
			const FMetasoundFrontendVertex* Trigger = Builder.FindNodeInput(NodeID, GetTriggerName());
			if (!Trigger)
			{
				return FGuid();
			}

			const FMetasoundFrontendEdge Edge = AddValidEdge(Builder, InSource.OnPlay.NodeID, InSource.OnPlay.VertexID, NodeID, Trigger->VertexID);
			if (!Edge.FromNodeID.IsValid())
			{
				return FGuid();
			}
		}
		return NodeID;
	}

	// Sets a data type through the node's configuration and SetNodeConfiguration, so the configuration and the interface agree.
	static bool SetDataTypeThroughConfiguration(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InVertexName,
		EVertexDirection InDirection, FName InDataType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		const FMetasoundFrontendClass* Class = Node ? InBuilder.FindDependency(Node->ClassID) : nullptr;
		if (!Class || !Node->Configuration.IsValid())
		{
			return false;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
		if (!Configuration.GetMutable().TrySetVertexDataType(*Class, *Node, InVertexName, InDirection, InDataType))
		{
			return false;
		}
		return InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}

	static FTopLevelAssetPath MakeAssetPath(FName InName)
	{
		return FTopLevelAssetPath(GetTransientPackage()->GetFName(), InName);
	}

	// Builds the frontend graph, and returns in OutLines every line at Display or above the build logged.
	static TUniquePtr<FFrontendGraph> CreateGraphCapturingLogs(const FMetasoundFrontendDocument& InDocument, FName InAssetName,
		TArray<FLoggedLine>& OutLines)
	{
		FLogCaptureContext& Capture = FLogCaptureContext::Get();
		Capture.Begin();
		TUniquePtr<FFrontendGraph> Graph = Frontend::FGraphBuilder::CreateGraph(InDocument, MakeAssetPath(InAssetName));
		OutLines = Capture.End();
		return Graph;
	}

	// The text the graph build logs at Display for a connected node with an unset vertex. The text names the node.
	static FString GetOmittedNodeMessage(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		const FString NodeName = Node ? Node->Name.ToString() : FString();
		return FString::Printf(TEXT("Omitted node [NodeID:%s, NodeName:%s]"), *InNodeID.ToString(), *NodeName);
	}

	// True if InLines holds nothing at Warning or above, and exactly one Display line containing each entry of InExpectedMessages.
	static bool LoggedOnlyDisplay(const TArray<FLoggedLine>& InLines, const TArray<FString>& InExpectedMessages)
	{
		const bool bHasWarningOrAbove = InLines.ContainsByPredicate([](const FLoggedLine& InLine)
		{
			return InLine.Verbosity <= ELogVerbosity::Warning;
		});
		if (bHasWarningOrAbove)
		{
			return false;
		}

		for (const FString& ExpectedMessage : InExpectedMessages)
		{
			const int32 NumMatches = InLines.FilterByPredicate([&ExpectedMessage](const FLoggedLine& InLine)
			{
				return (InLine.Verbosity == ELogVerbosity::Display) && InLine.Message.Contains(ExpectedMessage);
			}).Num();

			if (NumMatches != 1)
			{
				return false;
			}
		}
		return true;
	}

	// True if any line of InLines, at any captured verbosity, names the node.
	static bool HasLineNamingNode(const TArray<FLoggedLine>& InLines, const FGuid& InNodeID)
	{
		const FString NodeID = InNodeID.ToString();
		return InLines.ContainsByPredicate([&NodeID](const FLoggedLine& InLine)
		{
			return InLine.Message.Contains(NodeID);
		});
	}

	// Builds operators for the graph the way a non-dynamic source does, with every validation enabled.
	static TUniquePtr<FMetasoundGenerator> CreateGenerator(const FFrontendGraph& InGraph)
	{
		FOperatorBuilderSettings BuilderSettings;
		BuilderSettings.bFailOnAnyError = true;
		BuilderSettings.bPopulateInternalDataReferences = true;
		BuilderSettings.bValidateEdgeDataTypesMatch = true;
		BuilderSettings.bValidateNoCyclesInGraph = true;
		BuilderSettings.bValidateNoDuplicateInputs = true;
		BuilderSettings.bValidateOperatorOutputsAreBound = true;
		BuilderSettings.bValidateVerticesExist = true;

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 SamplesPerBlock = 256;
		const FOperatorSettings OperatorSettings{ SampleRate, static_cast<float>(SampleRate) / SamplesPerBlock };

		FMetasoundEnvironment Environment;
		Environment.SetValue<uint64>(CoreInterface::Environment::InstanceID, 123);

		FGeneratorInitParams GeneratorInitParams
		{
			.OperatorSettings = OperatorSettings,
			.BuilderSettings = MoveTemp(BuilderSettings),
			.Graph = MakeShared<const FFrontendGraph, ESPMode::ThreadSafe>(InGraph),
			.Environment = Environment,
			.AudioOutputNames = { Engine::OutputFormatMonoInterface::Outputs::MonoOut },
			.bBuildSynchronous = true,
			.AssetPath = MakeAssetPath("GraphBuilderUnsetNodesGenerator")
		};

		return MakeUnique<FMetasoundConstGraphGenerator>(MoveTemp(GeneratorInitParams));
	}

	static TArray<float> Render(FMetasoundGenerator& InGenerator, int32 InNumSamples)
	{
		TArray<float> Samples;
		Samples.SetNumZeroed(InNumSamples);
		const int32 NumRendered = InGenerator.OnGenerateAudio(Samples.GetData(), Samples.Num());
		Samples.SetNum(FMath::Max(NumRendered, 0));
		return Samples;
	}

	static bool HasSignal(const TArray<float>& InSamples)
	{
		return InSamples.ContainsByPredicate([](float InSample)
		{
			return !FMath::IsNearlyZero(InSample);
		});
	}

	static const FMetasoundFrontendVertex* FindDocumentVertex(const FMetasoundFrontendGraph& InDocumentGraph, const FGuid& InNodeID,
		const FGuid& InVertexID, EVertexDirection InDirection)
	{
		const FMetasoundFrontendNode* Node = InDocumentGraph.Nodes.FindByPredicate([&InNodeID](const FMetasoundFrontendNode& InNode)
		{
			return InNode.GetID() == InNodeID;
		});
		if (!Node)
		{
			return nullptr;
		}

		const TArray<FMetasoundFrontendVertex>& Vertices = (InDirection == EVertexDirection::Input) ? Node->Interface.Inputs : Node->Interface.Outputs;
		return Vertices.FindByPredicate([&InVertexID](const FMetasoundFrontendVertex& InVertex)
		{
			return InVertex.VertexID == InVertexID;
		});
	}

	// True if the frontend graph holds a core node for every node of the document's build page, and a data edge with the same
	// endpoints for every edge.
	static bool HasEveryNodeAndEdge(const FFrontendGraph& InGraph, const FMetasoundFrontendGraph& InDocumentGraph)
	{
		for (const FMetasoundFrontendNode& Node : InDocumentGraph.Nodes)
		{
			if (!InGraph.FindNode(Node.GetID()))
			{
				return false;
			}
		}

		if (InGraph.GetDataEdges().Num() != InDocumentGraph.Edges.Num())
		{
			return false;
		}

		for (const FMetasoundFrontendEdge& Edge : InDocumentGraph.Edges)
		{
			const INode* FromNode = InGraph.FindNode(Edge.FromNodeID);
			const INode* ToNode = InGraph.FindNode(Edge.ToNodeID);
			const FMetasoundFrontendVertex* FromVertex = FindDocumentVertex(InDocumentGraph, Edge.FromNodeID, Edge.FromVertexID, EVertexDirection::Output);
			const FMetasoundFrontendVertex* ToVertex = FindDocumentVertex(InDocumentGraph, Edge.ToNodeID, Edge.ToVertexID, EVertexDirection::Input);
			if (!FromNode || !ToNode || !FromVertex || !ToVertex)
			{
				return false;
			}

			const bool bHasEdge = InGraph.GetDataEdges().ContainsByPredicate(
				[FromNode, ToNode, FromVertex, ToVertex](const FDataEdge& InDataEdge)
				{
					return (InDataEdge.From.Node == FromNode) && (InDataEdge.From.Vertex.VertexName == FromVertex->Name)
						&& (InDataEdge.To.Node == ToNode) && (InDataEdge.To.Vertex.VertexName == ToVertex->Name);
				});
			if (!bHasEdge)
			{
				return false;
			}
		}
		return true;
	}
} // namespace Metasound::Test::GraphBuilderUnsetNodeTests

TEST_CLASS(MetasoundGraphBuilderUnsetNodeTests, "Audio.Metasound.GraphBuilder.UnsetNodes")
{
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> TestNodes;

	BEFORE_EACH()
	{
		TestNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
	}

	AFTER_EACH()
	{
		TestNodes.Reset();
	}

	// Nothing can reach a node without an edge, so the build omits it without a report. The check reads the frontend graph, because
	// the operator build never sees the node.
	TEST_METHOD(UnconnectedUnsetNodeIsOmittedSilently)
	{
		using namespace Metasound;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder Source("GraphBuilderUnsetNodesUnconnected");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		const FGuid SineID = AddSineToOutput(Source);
		ASSERT_THAT(IsTrue(SineID.IsValid(), TEXT("The sine node is added and connected")));
		const FGuid UnsetID = AddUnsetVariantNode(Source, false);
		ASSERT_THAT(IsTrue(UnsetID.IsValid(), TEXT("The unset variant node is added")));

		TArray<FLoggedLine> Logged;
		TUniquePtr<FFrontendGraph> Graph = CreateGraphCapturingLogs(Source.Get().GetConstDocumentChecked(), "GraphBuilderUnsetNodesUnconnected",
			Logged);
		ASSERT_THAT(IsTrue(Graph.IsValid(), TEXT("The build returns a graph")));
		ASSERT_THAT(IsNull(Graph->FindNode(UnsetID), TEXT("The unset node is not in the frontend graph")));
		ASSERT_THAT(IsNotNull(Graph->FindNode(SineID), TEXT("The sine node is in the frontend graph")));
		ASSERT_THAT(IsTrue(LoggedOnlyDisplay(Logged, {}),
			FString::Printf(TEXT("The build logs nothing at Warning or above:%s"), *DescribeLines(Logged))));
		ASSERT_THAT(IsFalse(HasLineNamingNode(Logged, UnsetID),
			FString::Printf(TEXT("The build logs no line naming the unset node:%s"), *DescribeLines(Logged))));
	}

	// Building operators for this graph with the unset node kept aborts a Development build.
	TEST_METHOD(ConnectedUnsetNodeLogsOneDisplayLineAndIsOmitted)
	{
		using namespace Metasound;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder Source("GraphBuilderUnsetNodesConnectedTrigger");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		const FGuid SineID = AddSineToOutput(Source);
		ASSERT_THAT(IsTrue(SineID.IsValid(), TEXT("The sine node is added and connected")));
		const FGuid UnsetID = AddUnsetVariantNode(Source, true);
		ASSERT_THAT(IsTrue(UnsetID.IsValid(), TEXT("The unset variant node is added with its trigger connected")));

		const FString ExpectedMessage = GetOmittedNodeMessage(Source.Get(), UnsetID);
		TestRunner->AddExpectedMessagePlain(ExpectedMessage, ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1);

		TArray<FLoggedLine> Logged;
		TUniquePtr<FFrontendGraph> Graph = CreateGraphCapturingLogs(Source.Get().GetConstDocumentChecked(),
			"GraphBuilderUnsetNodesConnectedTrigger", Logged);
		ASSERT_THAT(IsTrue(Graph.IsValid(), TEXT("The build still returns a graph")));
		ASSERT_THAT(IsNull(Graph->FindNode(UnsetID), TEXT("The unset node is not in the frontend graph")));
		ASSERT_THAT(IsNotNull(Graph->FindNode(SineID), TEXT("The sine node is in the frontend graph")));
		ASSERT_THAT(IsTrue(LoggedOnlyDisplay(Logged, { ExpectedMessage }),
			FString::Printf(TEXT("The build logs one Display line naming the node, and nothing at Warning or above:%s"), *DescribeLines(Logged))));

		const int32 NumDocumentEdges = Source.Get().FindConstBuildGraphChecked().Edges.Num();
		ASSERT_THAT(AreEqual(NumDocumentEdges - 1, Graph->GetDataEdges().Num(), TEXT("Only the trigger edge is left out")));
	}

	// U -> M -> D. M has an unset input and a typed output with an edge. Only a document the builder never validated holds such a node,
	// so the build reads a copy of the document with M's input cleared. The build omits both of M's edges and logs only M's Display line.
	TEST_METHOD(EdgesTouchingAnOmittedNodeAreSkippedWithoutAWarning)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder Source("GraphBuilderUnsetNodesSkippedEdges");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();

		TArray<FGuid> NodeIDs;
		for (int32 NodeIndex = 0; NodeIndex < 3; ++NodeIndex)
		{
			const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::FloatTimeVariant), 1);
			ASSERT_THAT(IsNotNull(Node, TEXT("The float and FTime variant node is added")));
			ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, Node->GetID(), GetInputName(), EVertexDirection::Input, GetFloatDataTypeName())));
			NodeIDs.Add(Node->GetID());
		}
		const FGuid& UpstreamID = NodeIDs[0];
		const FGuid& MiddleID = NodeIDs[1];
		const FGuid& DownstreamID = NodeIDs[2];
		ASSERT_THAT(IsTrue(ConnectByName(Builder, UpstreamID, GetOutputName(), MiddleID, GetInputName()).FromNodeID.IsValid()));
		ASSERT_THAT(IsTrue(ConnectByName(Builder, MiddleID, GetOutputName(), DownstreamID, GetInputName()).FromNodeID.IsValid()));

		FMetasoundFrontendDocument Document = Builder.GetConstDocumentChecked();
		FMetasoundFrontendGraph& DocumentGraph = Document.RootGraph.FindGraphChecked(Builder.GetBuildPageID());
		FMetasoundFrontendNode* Middle = DocumentGraph.Nodes.FindByPredicate([&MiddleID](const FMetasoundFrontendNode& InNode)
		{
			return InNode.GetID() == MiddleID;
		});
		ASSERT_THAT(IsNotNull(Middle));
		FMetasoundFrontendVertex* MiddleInput = Middle->Interface.Inputs.FindByPredicate([](const FMetasoundFrontendVertex& InVertex)
		{
			return InVertex.Name == GetInputName();
		});
		ASSERT_THAT(IsNotNull(MiddleInput));
		MiddleInput->TypeName = GVariantDataTypeName;
		ASSERT_THAT(IsNotNull(FindUnsetVertex(*Middle), TEXT("The copy's middle node has an unset input")));
		const FMetasoundFrontendVertex* MiddleOutput = Middle->Interface.Outputs.FindByPredicate([](const FMetasoundFrontendVertex& InVertex)
		{
			return InVertex.Name == GetOutputName();
		});
		ASSERT_THAT(IsTrue(MiddleOutput && (MiddleOutput->TypeName == GetFloatDataTypeName()), TEXT("The copy's middle node keeps a typed output")));

		const FString ExpectedMessage = GetOmittedNodeMessage(Builder, MiddleID);
		TestRunner->AddExpectedMessagePlain(ExpectedMessage, ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1);

		TArray<FLoggedLine> Logged;
		TUniquePtr<FFrontendGraph> Graph = CreateGraphCapturingLogs(Document, "GraphBuilderUnsetNodesSkippedEdges", Logged);
		ASSERT_THAT(IsTrue(Graph.IsValid(), TEXT("The build still returns a graph")));
		ASSERT_THAT(IsNull(Graph->FindNode(MiddleID), TEXT("The middle node is not in the frontend graph")));
		ASSERT_THAT(IsNotNull(Graph->FindNode(UpstreamID), TEXT("The upstream node is in the frontend graph")));
		ASSERT_THAT(IsNotNull(Graph->FindNode(DownstreamID), TEXT("The downstream node is in the frontend graph")));
		ASSERT_THAT(AreEqual(DocumentGraph.Edges.Num() - 2, Graph->GetDataEdges().Num(), TEXT("Both of the middle node's edges are left out")));
		ASSERT_THAT(IsTrue(LoggedOnlyDisplay(Logged, { ExpectedMessage }),
			FString::Printf(TEXT("The build logs one Display line naming the node, and no Warning:%s"), *DescribeLines(Logged))));
	}

	// The same sine graph is built twice, once with an unset node whose trigger input is connected. The typed nodes build with every
	// operator validation enabled and render the same samples.
	TEST_METHOD(TypedNodesBuildAndExecuteUnchanged)
	{
		using namespace Metasound;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder TypedSource("GraphBuilderUnsetNodesTypedOnly");
		FScopedSourceBuilder MixedSource("GraphBuilderUnsetNodesMixed");
		ASSERT_THAT(IsTrue(TypedSource.IsValid() && MixedSource.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		ASSERT_THAT(IsTrue(AddSineToOutput(TypedSource).IsValid(), TEXT("The sine node is added and connected")));
		ASSERT_THAT(IsTrue(AddSineToOutput(MixedSource).IsValid(), TEXT("The sine node is added and connected")));
		const FGuid UnsetID = AddUnsetVariantNode(MixedSource, true);
		ASSERT_THAT(IsTrue(UnsetID.IsValid(), TEXT("The unset variant node is added with its trigger connected")));
		TestRunner->AddExpectedMessagePlain(GetOmittedNodeMessage(MixedSource.Get(), UnsetID), ELogVerbosity::Display,
			EAutomationExpectedMessageFlags::Contains, 1);

		TUniquePtr<FFrontendGraph> TypedGraph = Frontend::FGraphBuilder::CreateGraph(TypedSource.Get().GetConstDocumentChecked(),
			MakeAssetPath("GraphBuilderUnsetNodesTypedOnly"));
		TUniquePtr<FFrontendGraph> MixedGraph = Frontend::FGraphBuilder::CreateGraph(MixedSource.Get().GetConstDocumentChecked(),
			MakeAssetPath("GraphBuilderUnsetNodesMixed"));
		ASSERT_THAT(IsTrue(TypedGraph.IsValid() && MixedGraph.IsValid(), TEXT("Both builds return a graph")));
		ASSERT_THAT(IsNull(MixedGraph->FindNode(UnsetID), TEXT("The unset node is not in the frontend graph")));

		TUniquePtr<FMetasoundGenerator> TypedGenerator = CreateGenerator(*TypedGraph);
		TUniquePtr<FMetasoundGenerator> MixedGenerator = CreateGenerator(*MixedGraph);
		ASSERT_THAT(IsTrue(TypedGenerator.IsValid() && MixedGenerator.IsValid(), TEXT("Both graphs build operators")));

		constexpr int32 NumSamples = 1024;
		const TArray<float> TypedSamples = Render(*TypedGenerator, NumSamples);
		const TArray<float> MixedSamples = Render(*MixedGenerator, NumSamples);
		ASSERT_THAT(AreEqual(NumSamples, TypedSamples.Num(), TEXT("The typed graph renders every sample")));
		ASSERT_THAT(IsTrue(HasSignal(TypedSamples), TEXT("The sine renders a signal")));
		ASSERT_THAT(IsTrue(TypedSamples == MixedSamples, TEXT("The graph with the omitted node renders the same samples")));
	}

	// A typed node of the same class, with the same trigger edge, builds like any other node. The graph holds every node and edge, and
	// nothing is logged.
	TEST_METHOD(GraphWithoutUnsetNodesBuildsAsBefore)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder Source("GraphBuilderUnsetNodesNone");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();
		ASSERT_THAT(IsTrue(AddSineToOutput(Source).IsValid(), TEXT("The sine node is added and connected")));
		const FGuid TypedID = AddUnsetVariantNode(Source, true);
		ASSERT_THAT(IsTrue(TypedID.IsValid(), TEXT("The variant node is added with its trigger connected")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, TypedID, GetInputName(), EVertexDirection::Input, GetFloatDataTypeName()),
			TEXT("The variant is typed")));
		ASSERT_THAT(IsNull(FindUnsetVertex(*Builder.FindNode(TypedID)), TEXT("The variant node has no unset vertex")));

		TArray<FLoggedLine> Logged;
		TUniquePtr<FFrontendGraph> Graph = CreateGraphCapturingLogs(Builder.GetConstDocumentChecked(), "GraphBuilderUnsetNodesNone", Logged);
		ASSERT_THAT(IsTrue(Graph.IsValid(), TEXT("The build returns a graph")));
		ASSERT_THAT(IsTrue(HasEveryNodeAndEdge(*Graph, Builder.FindConstBuildGraphChecked()), TEXT("Every node and edge is in the frontend graph")));
		ASSERT_THAT(IsTrue(LoggedOnlyDisplay(Logged, {}),
			FString::Printf(TEXT("The build logs nothing at Warning or above:%s"), *DescribeLines(Logged))));
	}

	TEST_METHOD(VariantNodeHasNoUnsetVertexOnceTyped)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::GraphBuilderUnsetNodeTests;

		const FName Float = GetFloatDataTypeName();
		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedSourceBuilder Source("GraphBuilderUnsetNodesPredicate");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();
		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::UnsetVariant), 1);
		ASSERT_THAT(IsNotNull(Node));
		const FGuid NodeID = Node->GetID();
		ASSERT_THAT(IsNotNull(FindUnsetVertex(*Node), TEXT("A new unset variant node")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, GetInputName(), EVertexDirection::Input, Float)));
		ASSERT_THAT(IsNull(FindUnsetVertex(*Builder.FindNode(NodeID)), TEXT("The variant node once typed")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
