// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendRegistries.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers data type inference in the UMetaSoundBuilderBase connect functions, and the UMetaSoundSourceBuilder live-audition callbacks. The live
// graph holds only the nodes the graph build keeps. Auditioning the builder turns on live updates. The callbacks send each document change
// to the dynamic operator transactor. The transactor logs an Error for a transaction on a node it does not hold, and any Error fails the
// test. Public API cannot observe which nodes the live graph holds, so the tests do not assert it.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::BuilderInferenceTests
{
	using EConnectable = Frontend::FConnectability::EConnectable;
	using EReason = Frontend::FConnectability::EReason;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetTimeDataTypeName()
	{
		return GetMetasoundDataTypeName<FTime>();
	}

	static FString JoinLines(const TArray<FString>& InLines)
	{
		return FString::Join(InLines, TEXT("; "));
	}

	static NodeConfigInferenceFixtures::FConnectabilityWithInference GetInferredConnectability(const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FMetasoundFrontendEdge& InEdge)
	{
		return NodeConfigInferenceFixtures::GetConnectabilityWithInference(InBuilder, InEdge);
	}

	static FMetaSoundBuilderNodeOutputHandle GetOutputHandle(const FMetasoundFrontendEdge& InEdge)
	{
		return FMetaSoundBuilderNodeOutputHandle(InEdge.FromNodeID, InEdge.FromVertexID);
	}

	static FMetaSoundBuilderNodeInputHandle GetInputHandle(const FMetasoundFrontendEdge& InEdge)
	{
		return FMetaSoundBuilderNodeInputHandle(InEdge.ToNodeID, InEdge.ToVertexID);
	}

	// One line per way the unset variant fixture node falls short of having float inferred, or an empty array.
	static TArray<FString> FindFloatInferenceProblems(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		using namespace NodeConfigDataTypeApiFixtures;

		TArray<FString> Problems;
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		if (!Node)
		{
			Problems.Add(TEXT("The node is missing"));
			return Problems;
		}

		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		const FName* Selection = Configuration ? Configuration->VariantSelections.Find("Type") : nullptr;
		if (!Selection || (*Selection != GetFloatDataTypeName()))
		{
			Problems.Add(TEXT("The configuration does not hold float"));
		}

		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InNodeID, GetInputName());
		if (!Input || (Input->TypeName != GetFloatDataTypeName()))
		{
			Problems.Add(TEXT("The input is not float"));
		}

		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InNodeID, GetOutputName());
		if (!Output || (Output->TypeName != GetFloatDataTypeName()))
		{
			Problems.Add(TEXT("The output is not float"));
		}

		if (FindUnsetVertex(*Node))
		{
			Problems.Add(TEXT("The node still has an unset vertex"));
		}
		return Problems;
	}

	// Clears the node's variant selections through its configuration. Its variant vertices become unset.
	static bool ClearVariantSelections(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		if (!Node)
		{
			return false;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
		FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration =
			Configuration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		if (!DynamicConfiguration)
		{
			return false;
		}

		DynamicConfiguration->VariantSelections.Reset();
		return InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}

	// Owns a transient patch builder object for the connect function tests. Releases its document from the builder registry when it
	// goes out of scope.
	class FScopedPatchBuilderObject
	{
	public:
		explicit FScopedPatchBuilderObject(FName InBuilderName)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundPatchBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InBuilderName, Result);
			if (NewBuilder && (Result == EMetaSoundBuilderResult::Succeeded))
			{
				PatchBuilder = NewBuilder;
				ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
			}
		}

		~FScopedPatchBuilderObject()
		{
			if (PatchBuilder)
			{
				Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
			}
		}

		FScopedPatchBuilderObject(const FScopedPatchBuilderObject&) = delete;
		FScopedPatchBuilderObject& operator=(const FScopedPatchBuilderObject&) = delete;

		bool IsValid() const
		{
			return PatchBuilder != nullptr;
		}

		UMetaSoundBuilderBase& GetObject() const
		{
			check(PatchBuilder);
			return *PatchBuilder;
		}

		FMetaSoundFrontendDocumentBuilder& Get() const
		{
			check(PatchBuilder);
			return PatchBuilder->GetBuilder();
		}

	private:
		UMetaSoundPatchBuilder* PatchBuilder = nullptr;
		FMetasoundFrontendClassName ClassName;
	};
} // namespace Metasound::Test::BuilderInferenceTests

TEST_CLASS(MetasoundBuilderInferenceTests, "Audio.Metasound.Builder.Inference")
{
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> TestNodes;
	TUniquePtr<Metasound::Test::NodeConfigInferenceFixtures::FScopedInferenceProbeNode> ProbeNode;

	BEFORE_EACH()
	{
		TestNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
		ProbeNode = MakeUnique<Metasound::Test::NodeConfigInferenceFixtures::FScopedInferenceProbeNode>();
	}

	AFTER_EACH()
	{
		ProbeNode.Reset();
		TestNodes.Reset();
	}

	bool AreFixturesRegistered() const
	{
		return TestNodes.IsValid() && TestNodes->IsRegistered() && ProbeNode.IsValid() && ProbeNode->IsRegistered();
	}

	TEST_METHOD(ConnectNodesInfersTheDataTypeOfAnUnsetInput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceConnectNodes");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsNotNull(FindUnsetVertex(*Builder.FindNode(UnsetID)), TEXT("The variant node starts unset")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID, GetInputName());

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Patch.GetObject().ConnectNodes(GetOutputHandle(Edge), GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodes succeeds")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *JoinLines(Problems))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The edge exists, with the input's vertex ID kept")));
	}

	TEST_METHOD(ConnectNodeOutputToGraphOutputInfersTheDataTypeOfAnUnsetOutput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceConnectToGraphOutput");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid FloatOutputID = AddGraphOutput(Builder, "FloatOut", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatOutputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdgeToGraphOutput(Builder, UnsetID, GetOutputName(), FloatOutputID);

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Patch.GetObject().ConnectNodeOutputToGraphOutput("FloatOut", GetOutputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodeOutputToGraphOutput succeeds")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *JoinLines(Problems))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The edge exists, with the output's vertex ID kept")));
	}

	TEST_METHOD(ConnectNodeInputToGraphInputInfersTheDataTypeOfAnUnsetInput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceConnectFromGraphInput");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID, GetInputName());

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Patch.GetObject().ConnectNodeInputToGraphInput("FloatIn", GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodeInputToGraphInput succeeds")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *JoinLines(Problems))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The edge exists, with the input's vertex ID kept")));
	}

	// Both of the FTime node's vertices carry an edge, so neither can be retyped and every edge to or from it needs a converter. Each
	// connect function refuses the edge with the invalid-edge result and changes nothing.
	TEST_METHOD(AnEdgeThatNeedsAConverterIsRefusedAsToday)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetFloatDataTypeName(), GetTimeDataTypeName()).IsEmpty(),
			TEXT("A converter from float to FTime is registered")));
		ASSERT_THAT(IsFalse(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetTimeDataTypeName(), GetFloatDataTypeName()).IsEmpty(),
			TEXT("A converter from FTime to float is registered")));
		FScopedPatchBuilderObject Patch("BuilderInferenceConverter");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid FloatOutputID = AddGraphOutput(Builder, "FloatOut", GetFloatDataTypeName());
		const FGuid TimeOutputID = AddGraphOutput(Builder, "TimeOut", GetTimeDataTypeName());
		const FGuid TimeNodeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TimeInputID.IsValid() && FloatOutputID.IsValid() && TimeOutputID.IsValid()
			&& TimeNodeID.IsValid(),
			TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeFromGraphInput(Builder, TimeInputID, TimeNodeID, GetInputName())),
			TEXT("The FTime node's input carries an edge")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, TimeNodeID, GetOutputName(), TimeOutputID)),
			TEXT("The FTime node's output carries an edge")));

		const FMetasoundFrontendEdge IntoNode = MakeEdgeFromGraphInput(Builder, FloatInputID, TimeNodeID, GetInputName());
		const FMetasoundFrontendEdge OutOfNode = MakeEdgeToGraphOutput(Builder, TimeNodeID, GetOutputName(), FloatOutputID);
		ASSERT_THAT(IsTrue(GetInferredConnectability(Builder, IntoNode).Connectable == EConnectable::YesWithConverterNode,
			TEXT("float into the FTime node needs a converter")));
		ASSERT_THAT(IsTrue(GetInferredConnectability(Builder, OutOfNode).Connectable == EConnectable::YesWithConverterNode,
			TEXT("The FTime node into a float graph output needs a converter")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot NodeBefore = TakeNodeSnapshot(Builder, TimeNodeID);

		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodes' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodeInputToGraphInput' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodeOutputToGraphOutput' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodes(GetOutputHandle(IntoNode), GetInputHandle(IntoNode), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodes refuses an edge that needs a converter")));

		Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodeInputToGraphInput("FloatIn", GetInputHandle(IntoNode), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodeInputToGraphInput refuses an edge that needs a converter")));

		Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodeOutputToGraphOutput("FloatOut", GetOutputHandle(OutOfNode), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodeOutputToGraphOutput refuses an edge that needs a converter")));

		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, TimeNodeID, NodeBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The FTime node keeps its data type: %s"), *JoinLines(Differences))));
	}

	// The probe's Extra already feeds the typed node, so connecting the typed node's output to the probe's unset input would close a loop.
	TEST_METHOD(AnEdgeThatWouldCloseALoopThroughInferenceIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceLoop");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid ProbeID = AddProbeNode(Builder);
		const FGuid TypedID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(ProbeID.IsValid() && TypedID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdge(Builder, ProbeID, GetProbeExtraOutputName(), TypedID, GetInputName())),
			TEXT("The probe's Extra feeds the typed node")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, TypedID, GetOutputName(), ProbeID, GetProbeInputName());
		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, Edge);
		ASSERT_THAT(IsTrue((Connectability.Connectable == EConnectable::No) && (Connectability.Reason == EReason::CausesLoop),
			TEXT("The edge would close a loop")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProbeBefore = TakeNodeSnapshot(Builder, ProbeID);

		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodes' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodes(GetOutputHandle(Edge), GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodes refuses the loop")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge)));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ProbeID, ProbeBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The probe stays unset: %s"), *JoinLines(Differences))));
	}

	// The unset variant lists float and int32, and FTime casts to neither.
	TEST_METHOD(AnUnsupportedDataTypeIsRefusedWithTheInvalidEdgeResult)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceUnsupported");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(TimeInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, TimeInputID, UnsetID, GetInputName());
		ASSERT_THAT(IsTrue(GetInferredConnectability(Builder, Edge).Connectable == EConnectable::No, TEXT("FTime cannot be inferred")));
		const FNodeSnapshot UnsetBefore = TakeNodeSnapshot(Builder, UnsetID);

		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodes' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
		TestRunner->AddExpectedMessagePlain(TEXT("'ConnectNodeInputToGraphInput' failed: 'Mismatched DataType'"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodes(GetOutputHandle(Edge), GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodes refuses an unsupported data type")));

		Result = EMetaSoundBuilderResult::Succeeded;
		Patch.GetObject().ConnectNodeInputToGraphInput("TimeIn", GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Failed, TEXT("ConnectNodeInputToGraphInput refuses an unsupported data type")));

		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge)));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, UnsetID, UnsetBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The node stays unset: %s"), *JoinLines(Differences))));
	}

	// Every callback that names a node meets an unset node the live graph omits. One unset node exists when the audition starts, and one
	// is added after. Each gets a literal set and cleared on its non-variant trigger input. That input also gets an edge added and removed,
	// and then the node is removed. A typed node added during the audition joins the live graph without error.
	TEST_METHOD(LiveAuditionSkipsANodeWithAnUnsetVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedLiveAuditionSourceBuilder Source("BuilderInferenceLiveUnset");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();

		const FGuid UnsetBeforeID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		const FGuid TypedBeforeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(UnsetBeforeID.IsValid() && TypedBeforeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(Source.StartLiveAudition(), TEXT("Auditioning with live updates turns them on")));

		const FGuid UnsetAfterID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		const FGuid TypedAfterID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(UnsetAfterID.IsValid() && TypedAfterID.IsValid(), TEXT("Every node is added during the audition")));

		for (const FGuid& UnsetID : { UnsetBeforeID, UnsetAfterID })
		{
			ASSERT_THAT(IsNotNull(FindUnsetVertex(*Builder.FindNode(UnsetID)), TEXT("The variant node is unset")));
			const FMetasoundFrontendVertex* Trigger = Builder.FindNodeInput(UnsetID, GetTriggerName());
			ASSERT_THAT(IsNotNull(Trigger));
			const FGuid TriggerID = Trigger->VertexID;

			// OnNodeInputLiteralSet and OnRemovingNodeInputLiteral
			FMetasoundFrontendLiteral TriggerLiteral;
			TriggerLiteral.Set(true);
			ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(UnsetID, TriggerID, TriggerLiteral), TEXT("The trigger input takes a literal")));
			ASSERT_THAT(IsTrue(Builder.RemoveNodeInputDefault(UnsetID, TriggerID), TEXT("The trigger input's literal is cleared")));

			// OnEdgeAdded and OnRemoveSwappingEdge
			const FMetasoundFrontendEdge TriggerEdge{ Source.OnPlay.NodeID, Source.OnPlay.VertexID, UnsetID, TriggerID };
			ASSERT_THAT(IsTrue(AddValidEdge(Builder, TriggerEdge), TEXT("OnPlay drives the unset node's trigger")));
			ASSERT_THAT(IsTrue(Builder.RemoveEdgeToNodeInput(UnsetID, TriggerID), TEXT("The trigger edge is removed")));

			// OnRemoveSwappingNode
			ASSERT_THAT(IsTrue(Builder.RemoveNode(UnsetID), TEXT("The unset node is removed")));
			ASSERT_THAT(IsNull(Builder.FindNode(UnsetID)));
		}
	}

	// Inference sets the data type of an unset node during the audition, so the live builder adds the node and then its edge. Clearing the variant
	// removes the edge from the document and the node from the live graph. Typing the node again adds it back. Sending the transactor a
	// node it does not hold logs an Error.
	TEST_METHOD(InferenceUnderLiveAuditionAddsAndRemovesTheNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedLiveAuditionSourceBuilder Source("BuilderInferenceLiveInference");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();
		ASSERT_THAT(IsTrue(Source.StartLiveAudition(), TEXT("Auditioning with live updates turns them on")));

		const FGuid TypedID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(TypedID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, TypedID, GetOutputName(), UnsetID, GetInputName());
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Source.GetObject().ConnectNodes(GetOutputHandle(Edge), GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodes infers float")));
		ASSERT_THAT(IsFalse(TestRunner->HasAnyErrors(), TEXT("The live update logs no error")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *JoinLines(Problems))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The document holds the edge")));

		ASSERT_THAT(IsTrue(ClearVariantSelections(Builder, UnsetID), TEXT("The node's variant is cleared")));
		ASSERT_THAT(IsNotNull(FindUnsetVertex(*Builder.FindNode(UnsetID)), TEXT("The node is unset again")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge), TEXT("The edge to the unset input is removed from the document")));

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, UnsetID, GetInputName(), EVertexDirection::Input, GetFloatDataTypeName()),
			TEXT("The node is typed through its configuration")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, Edge), TEXT("The typed node takes the edge again")));
		ASSERT_THAT(IsTrue(Builder.RemoveNode(UnsetID), TEXT("The node is removed")));
		ASSERT_THAT(IsTrue(Builder.RemoveNode(TypedID), TEXT("The typed node is removed")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
