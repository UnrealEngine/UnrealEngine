// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundVertex.h"

// Covers FMetaSoundFrontendDocumentBuilder::TryAddEdgeWithDataTypeInference on an edge that needs a data type inferred: the data types it sets, the
// error and unchanged document on refusal, the restore of each connected node and its edges after a failed commit, and the retype of a
// typed input whose edge is replaced. AddEdge itself stays strict and infers nothing. The probe configuration forces a failure after
// the commit. It resolves a requested data type to another after the builder infers the edge, so the edge is invalid once the data types are
// set. The CAT Make and Break configurations are private to
// MetasoundStandardNodes, so the tests reach those nodes by class name and set them through the base configuration struct.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigInferenceAddEdgeTests
{
	using EConnectable = Frontend::FConnectability::EConnectable;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetTimeDataTypeName()
	{
		return GetMetasoundDataTypeName<FTime>();
	}

	static FString JoinLines(const TArray<FString>& InLines)
	{
		return FString::Join(InLines, TEXT("; "));
	}

	static const FMetasoundFrontendVertex* FindVertex(const TArray<FMetasoundFrontendVertex>& InVertices, FName InName)
	{
		return InVertices.FindByPredicate([InName](const FMetasoundFrontendVertex& InVertex)
		{
			return InVertex.Name == InName;
		});
	}

	static bool TryAddEdgeCopy(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge)
	{
		return InBuilder.TryAddEdgeWithDataTypeInference(InEdge, true);
	}

	// The warning TryAddEdgeWithDataTypeInference logs when the edge it inferred from turns invalid once the data types are set.
	static const TCHAR* GetInvalidAfterCommitError()
	{
		return TEXT("the edge is not valid once the inferred data types are set");
	}

	static bool IsNodeModified(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
#if WITH_EDITORONLY_DATA
		return InBuilder.GetConstDocumentChecked().Metadata.ModifyContext.GetNodeIDsModified().Contains(InNodeID);
#else
		return true;
#endif // WITH_EDITORONLY_DATA
	}

	// Calls a function on each configuration update the builder broadcasts for its build page while in scope. A test reads the
	// document between the apply step and what follows it.
	class FScopedConfigurationUpdateListener
	{
	public:
		FScopedConfigurationUpdateListener(FMetaSoundFrontendDocumentBuilder& InBuilder, TFunction<void()> InOnUpdated)
			: Builder(InBuilder)
		{
			Frontend::FGraphModifyDelegates& GraphDelegates = Builder.GetDocumentDelegates().FindGraphDelegatesChecked(Builder.GetBuildPageID());
			Handle = GraphDelegates.NodeDelegates.OnNodeConfigurationUpdated.AddLambda([OnUpdated = MoveTemp(InOnUpdated)](int32 /*InNodeIndex*/)
			{
				OnUpdated();
			});
		}

		~FScopedConfigurationUpdateListener()
		{
			Frontend::FGraphModifyDelegates& GraphDelegates = Builder.GetDocumentDelegates().FindGraphDelegatesChecked(Builder.GetBuildPageID());
			GraphDelegates.NodeDelegates.OnNodeConfigurationUpdated.Remove(Handle);
		}

		FScopedConfigurationUpdateListener(const FScopedConfigurationUpdateListener&) = delete;
		FScopedConfigurationUpdateListener& operator=(const FScopedConfigurationUpdateListener&) = delete;

	private:
		FMetaSoundFrontendDocumentBuilder& Builder;
		FDelegateHandle Handle;
	};

	// Makes the probe resolve the data type TryAddEdgeWithDataTypeInference sets to InResolvedDataType, after the CanSetVertexDataType calls
	// GetConnectability makes for InEdge. Those calls are counted on the document as it is now.
	static void ResolveProbeDataTypeAfterInference(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge,
		FName InResolvedDataType)
	{
		using namespace NodeConfigInferenceFixtures;

		ResetProbeState();
		GetConnectabilityWithInference(InBuilder, InEdge);
		const int32 NumInferenceCalls = GetProbeState().NumCanSetCalls;
		ResetProbeState();
		GetProbeState().ResolveDataTypeAfterNumCanSetCalls = NumInferenceCalls;
		GetProbeState().ResolvedDataType = InResolvedDataType;
	}
} // namespace Metasound::Test::NodeConfigInferenceAddEdgeTests

TEST_CLASS(MetasoundNodeConfigInferenceAddEdgeTests, "Audio.Metasound.NodeConfig.Inference.AddEdge")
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

	// An edge that connects as it is changes no data type. A caller replacing the input's edge removes it first.
	TEST_METHOD(YesConnectsWithoutARetype)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeYes");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FirstInputID = AddGraphInput(Builder, "FirstIn", GetFloatDataTypeName());
		const FGuid SecondInputID = AddGraphInput(Builder, "SecondIn", GetFloatDataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(FirstInputID.IsValid() && SecondInputID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge FirstEdge = MakeEdgeFromGraphInput(Builder, FirstInputID, ConsumerID, GetInputName());
		const FMetasoundFrontendEdge SecondEdge = MakeEdgeFromGraphInput(Builder, SecondInputID, ConsumerID, GetInputName());
		const FNodeSnapshot Before = TakeNodeSnapshot(Builder, ConsumerID);

		FScopedBuilderEventRecorder Recorder(Builder);
		const FConnectabilityWithInference Connectability = GetConnectabilityWithInference(Builder, FirstEdge);
		ASSERT_THAT(IsTrue((Connectability.Connectable == EConnectable::Yes) && Connectability.InferredVertexDataTypes.IsEmpty(),
			TEXT("The first edge connects as it is")));
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, FirstEdge), TEXT("A castable edge is added")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(FirstEdge)));

		ASSERT_THAT(IsTrue(ReplaceEdge(Builder, SecondEdge), TEXT("A castable edge replaces the input's edge the caller removes")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(FirstEdge), TEXT("The input's earlier edge is removed")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(SecondEdge)));
		ASSERT_THAT(AreEqual(1, Builder.FindConstBuildGraphChecked().Edges.Num()));

		ASSERT_THAT(AreEqual(0, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("No configuration is updated")));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ConsumerID, Before);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The consumer keeps its data type: %s"), *JoinLines(Differences))));
	}

	TEST_METHOD(ConverterAndNoReturnFalse)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeRefused");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid TimeOutputID = AddGraphOutput(Builder, "TimeOut", GetTimeDataTypeName());
		const FGuid ConnectedTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TimeInputID.IsValid() && TimeOutputID.IsValid() && ConnectedTimeID.IsValid()
			&& UnsetID.IsValid(),
			TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ConnectedTimeID, GetOutputName(), TimeOutputID))));

		const FMetasoundFrontendEdge ConverterEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, ConnectedTimeID, GetInputName());
		const FMetasoundFrontendEdge RefusedEdge = MakeEdgeFromGraphInput(Builder, TimeInputID, UnsetID, GetInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, ConverterEdge).Connectable == EConnectable::YesWithConverterNode,
			TEXT("The first edge needs a converter")));
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, RefusedEdge).Connectable == EConnectable::No,
			TEXT("The second edge cannot connect")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ConnectedBefore = TakeNodeSnapshot(Builder, ConnectedTimeID);
		const FNodeSnapshot UnsetBefore = TakeNodeSnapshot(Builder, UnsetID);
		FScopedBuilderEventRecorder Recorder(Builder);

		TestRunner->AddExpectedErrorPlain(TEXT("the data types connect only through a converter node"), EAutomationExpectedErrorFlags::Contains, 1);
		TestRunner->AddExpectedErrorPlain(TEXT("the data types are incompatible"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, ConverterEdge), TEXT("An edge that needs a converter is refused")));
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, RefusedEdge), TEXT("An edge that cannot connect is refused")));
		ASSERT_THAT(IsTrue(Recorder.Kinds.IsEmpty(), TEXT("Nothing is broadcast")));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, ConnectedTimeID, ConnectedBefore).IsEmpty()));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, UnsetID, UnsetBefore).IsEmpty()));
	}

	TEST_METHOD(InfersTheDataTypeOfAnUnsetInput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeInfers");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendNodeInterface Before = Builder.FindNode(UnsetID)->Interface;
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID, GetInputName());

#if WITH_EDITORONLY_DATA
		Builder.GetConstDocumentChecked().Metadata.ModifyContext.Reset();
#endif // WITH_EDITORONLY_DATA
		FScopedBuilderEventRecorder Recorder(Builder);
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is added through inference")));

		const FMetasoundFrontendNode* Node = Builder.FindNode(UnsetID);
		ASSERT_THAT(IsNotNull(Node));
		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsNotNull(Configuration));
		const FName* Selection = Configuration->VariantSelections.Find("Type");
		ASSERT_THAT(IsTrue(Selection && (*Selection == GetFloatDataTypeName()), TEXT("The configuration holds float")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FindVertex(Node->Interface.Inputs, GetInputName())->TypeName, TEXT("The input follows")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FindVertex(Node->Interface.Outputs, GetOutputName())->TypeName, TEXT("The output follows")));
		ASSERT_THAT(IsTrue(FindVertex(Node->Interface.Inputs, GetInputName())->VertexID == FindVertex(Before.Inputs, GetInputName())->VertexID,
			TEXT("The input keeps its ID")));
		ASSERT_THAT(IsTrue(Node->ClassInterfaceOverride.IsValid(), TEXT("The applied interface is stored as the override")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The edge exists")));
		ASSERT_THAT(AreEqual(1, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("OnNodeConfigurationUpdated fires once")));
		ASSERT_THAT(IsTrue(Recorder.NodeIDs[Recorder.Find(TEXT("ConfigurationUpdated"))] == UnsetID));
		ASSERT_THAT(IsTrue(IsNodeModified(Builder, UnsetID), TEXT("The node is in the modify context")));
	}

	// Both vertices have data types and neither lists the other's, so both take the first common data type in the consumer's list.
	TEST_METHOD(SetsBothVerticesToTheCommonDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeBoth");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, GetInt32DataTypeName());
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));

		FScopedBuilderEventRecorder Recorder(Builder);
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName()))));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Builder.FindNodeOutput(ProducerID, GetOutputName())->TypeName,
			TEXT("The producer takes float")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Builder.FindNodeInput(ConsumerID, GetInputName())->TypeName, TEXT("The consumer takes float")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName()))));
		ASSERT_THAT(AreEqual(2, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("Each vertex's node is updated once")));
	}

	// The unset probe feeds an input, and the caller removes the input's edge first. The configuration is asked before it is set, and
	// the set is committed through the apply step before the new edge is added.
	TEST_METHOD(StepsRunInOrder)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeOrder");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ProbeID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge OldEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, OldEdge), TEXT("The consumer's input already has an edge")));
		const FMetasoundFrontendEdge NewEdge = MakeEdge(Builder, ProbeID, GetProbeOutputName(), ConsumerID, GetInputName());

		bool bApplied = false;
		bool bSetWhenApplied = false;
		bool bNewEdgeAbsentWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProbeID, &NewEdge, &bApplied, &bSetWhenApplied,
			&bNewEdgeAbsentWhenApplied]()
		{
			bApplied = true;
			const FMetasoundFrontendNode* Node = Builder.FindNode(ProbeID);
			const FMetaSoundInferenceProbeTestNodeConfiguration* Configuration = Node
				? Node->Configuration.GetPtr<FMetaSoundInferenceProbeTestNodeConfiguration>()
				: nullptr;
			const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(ProbeID, GetProbeOutputName());
			bSetWhenApplied = Configuration && (Configuration->DataType == GetFloatDataTypeName()) && Output
				&& (Output->TypeName == GetFloatDataTypeName());
			bNewEdgeAbsentWhenApplied = !Builder.ContainsEdge(NewEdge);
		});

		ResetProbeState();
		FScopedBuilderEventRecorder Recorder(Builder);
		ASSERT_THAT(IsTrue(ReplaceEdge(Builder, NewEdge), TEXT("The probe output is inferred and connected")));

		const FProbeState& State = GetProbeState();
		ASSERT_THAT(AreEqual(1, State.NumTrySetCalls, TEXT("The setter runs once")));
		ASSERT_THAT(IsTrue(State.NumCanSetCalls >= 1, TEXT("GetConnectability asks CanSetVertexDataType")));
		ASSERT_THAT(AreEqual(FString(TEXT("TrySet")), State.Calls.Last(), TEXT("Every can-set call comes before the setter")));

		ASSERT_THAT(IsTrue(bApplied, TEXT("The configuration update was broadcast")));
		ASSERT_THAT(IsTrue(bSetWhenApplied, TEXT("The configuration is stored and the interface applied when the update is broadcast")));
		ASSERT_THAT(IsTrue(bNewEdgeAbsentWhenApplied, TEXT("The new edge is not added before the apply")));

		const int32 RemovedIndex = Recorder.Find(TEXT("EdgeRemoved"));
		const int32 UpdatedIndex = Recorder.Find(TEXT("ConfigurationUpdated"));
		const int32 AddedIndex = Recorder.Find(TEXT("EdgeAdded"));
		ASSERT_THAT(IsTrue((RemovedIndex != INDEX_NONE) && (RemovedIndex < UpdatedIndex) && (UpdatedIndex < AddedIndex),
			FString::Printf(TEXT("The caller's removal, then the apply, then the add: %s"), *FString::Join(Recorder.Kinds, TEXT(", ")))));
		ASSERT_THAT(IsTrue(Recorder.Edges[RemovedIndex] == OldEdge, TEXT("The removed edge is the input's earlier edge")));
		ASSERT_THAT(IsTrue(Recorder.Edges[AddedIndex] == NewEdge, TEXT("The added edge is the new edge")));
		ASSERT_THAT(AreEqual(1, Recorder.Count(TEXT("EdgeRemoved"))));
		ASSERT_THAT(AreEqual(1, Recorder.Count(TEXT("EdgeAdded"))));
	}

	// The probe resolves float to int32 once the builder has inferred float from its first answer, so the edge from the float graph input
	// no longer casts once the data type is set. IsValidEdge catches it, the probe is restored from the copy saved before the commit, and the
	// edge is never added.
	TEST_METHOD(EdgeThatTurnsInvalidAfterTheCommitRestoresTheSavedNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetFloatDataTypeName(), GetInt32DataTypeName()), TEXT("float does not cast to int32")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeInvalid");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, ProbeID, GetProbeInputName());
		const FConnectabilityWithInference Connectability = GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference() && (Connectability.InferredVertexDataTypes[0].DataType == GetFloatDataTypeName()),
			TEXT("The edge connects once the probe takes float")));
		const FNodeSnapshot ProbeBefore = TakeNodeSnapshot(Builder, ProbeID);

		bool bResolvedWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProbeID, &bResolvedWhenApplied]()
		{
			const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(ProbeID, GetProbeInputName());
			bResolvedWhenApplied |= (Input && (Input->TypeName == GetInt32DataTypeName()));
		});

		ResolveProbeDataTypeAfterInference(Builder, Edge, GetInt32DataTypeName());
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused")));
		ASSERT_THAT(AreEqual(1, GetProbeState().NumTrySetCalls, TEXT("The setter ran")));
		ASSERT_THAT(IsTrue(bResolvedWhenApplied, TEXT("The probe held int32 after the commit")));
		ASSERT_THAT(AreEqual(2, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("The commit and the restore each broadcast")));
		ASSERT_THAT(AreEqual(0, Recorder.Count(TEXT("EdgeAdded")), TEXT("The edge is never added")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge)));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ProbeID, ProbeBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(
			TEXT("The configuration, override, interface with its vertex IDs, and literals equal the saved copy: %s"), *JoinLines(Differences))));
	}

	// The inference removes no edge. The caller removes the input's earlier edge, and every other edge stays.
	TEST_METHOD(AddEdgeRemovesNoEdge)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeReplace");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FirstInputID = AddGraphInput(Builder, "FirstIn", GetFloatDataTypeName());
		const FGuid SecondInputID = AddGraphInput(Builder, "SecondIn", GetFloatDataTypeName());
		const FGuid FloatOutputID = AddGraphOutput(Builder, "FloatOut", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid OtherID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(FirstInputID.IsValid() && SecondInputID.IsValid() && FloatOutputID.IsValid() && ProbeID.IsValid() && ConsumerID.IsValid()
			&& OtherID.IsValid(), TEXT("Every node is added")));

		const FMetasoundFrontendEdge OldEdge = MakeEdgeFromGraphInput(Builder, FirstInputID, ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, OldEdge)));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ConsumerID, GetOutputName(), FloatOutputID))));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeFromGraphInput(Builder, SecondInputID, OtherID, GetInputName()))));

		TArray<FMetasoundFrontendEdge> Expected = GetSortedEdges(Builder);
		const FMetasoundFrontendEdge NewEdge = MakeEdge(Builder, ProbeID, GetProbeOutputName(), ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(Builder.RemoveEdgeToNodeInput(ConsumerID, NewEdge.ToVertexID), TEXT("The caller removes the input's edge")));
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, NewEdge)));

		Expected.Remove(OldEdge);
		Expected.Add(NewEdge);
		ASSERT_THAT(AreEqual(Expected.Num(), Builder.FindConstBuildGraphChecked().Edges.Num(),
			TEXT("No edge but the one the caller removed is gone")));
		for (const FMetasoundFrontendEdge& Edge : Expected)
		{
			ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("Every edge but the input's earlier one remains, and the new edge is added")));
		}
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(OldEdge)));
	}

	// A typed consumer input with an edge is retypable when no other changed vertex carries an edge, because the caller replaces that
	// edge. The answer is the same with the edge in place, as a hover asks, and with it removed, as the commit asks.
	TEST_METHOD(TypedInputWhoseOwnEdgeIsReplacedIsRetyped)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeOwnEdge");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TimeInputID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge OldEdge = MakeEdgeFromGraphInput(Builder, TimeInputID, ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, OldEdge), TEXT("The FTime consumer's input has an edge")));
		const FMetasoundFrontendEdge NewEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, ConsumerID, GetInputName());

		const FConnectabilityWithInference Hover = GetConnectabilityWithInference(Builder, NewEdge);
		ASSERT_THAT(IsTrue(Hover.ConnectsByInference(), TEXT("With its edge in place, the input can be retyped")));
		ASSERT_THAT(AreEqual(1, Hover.InferredVertexDataTypes.Num()));
		ASSERT_THAT(IsTrue((Hover.InferredVertexDataTypes[0].NodeID == ConsumerID)
			&& (Hover.InferredVertexDataTypes[0].DataType == GetFloatDataTypeName()), TEXT("The consumer's input takes float")));
		ASSERT_THAT(IsTrue(Hover.PossibleConverterNodeClasses.IsEmpty(), TEXT("A retype comes before a converter")));

		ASSERT_THAT(IsTrue(Builder.RemoveEdgeToNodeInput(ConsumerID, NewEdge.ToVertexID), TEXT("The caller removes the input's edge")));
		const FConnectabilityWithInference Commit = GetConnectabilityWithInference(Builder, NewEdge);
		ASSERT_THAT(IsTrue(Commit.ConnectsByInference() && (Commit.InferredVertexDataTypes.Num() == 1)
			&& (Commit.InferredVertexDataTypes[0].NodeID == ConsumerID) && (Commit.InferredVertexDataTypes[0].DataType == GetFloatDataTypeName()),
			TEXT("With its edge removed, the answer is the same")));

		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, NewEdge), TEXT("The edge is added through inference")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(NewEdge)));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(OldEdge)));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Builder.FindNodeInput(ConsumerID, GetInputName())->TypeName, TEXT("The input takes float")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Builder.FindNodeOutput(ConsumerID, GetOutputName())->TypeName, TEXT("The output follows")));
	}

	// The Break's mono output feeds another node, so widening it would remove a connected vertex. The Make's output is connected too,
	// so it cannot adapt to the Break instead.
	TEST_METHOD(RetypeThatRemovesAConnectedVertexIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeCatConnected");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid StereoMakeID = AddNodeOfClass(Builder, GetCatMakeClassName());
		const FGuid StereoBreakID = AddNodeOfClass(Builder, GetCatBreakClassName());
		const FGuid MonoBreakID = AddNodeOfClass(Builder, GetCatBreakClassName());
		const FGuid MonoMakeID = AddNodeOfClass(Builder, GetCatMakeClassName());
		ASSERT_THAT(IsTrue(StereoMakeID.IsValid() && StereoBreakID.IsValid() && MonoBreakID.IsValid() && MonoMakeID.IsValid(),
			TEXT("The CAT nodes are registered and added")));

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, StereoMakeID, GetCatMakeFormatVertexName(), EVertexDirection::Output,
			GetCatStereoFormat())));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, StereoBreakID, GetCatBreakFormatVertexName(), EVertexDirection::Input,
			GetCatStereoFormat())));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, MonoBreakID, GetCatBreakFormatVertexName(), EVertexDirection::Input,
			GetCatMonoFormat())));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, MonoMakeID, GetCatMakeFormatVertexName(), EVertexDirection::Output,
			GetCatMonoFormat())));

		const FMetasoundFrontendNode* MonoBreakNode = Builder.FindNode(MonoBreakID);
		ASSERT_THAT(AreEqual(1, MonoBreakNode->Interface.Outputs.Num(), TEXT("A mono Break has one output")));
		const FName MonoOutputName = MonoBreakNode->Interface.Outputs[0].Name;
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdge(Builder, MonoBreakID, MonoOutputName, MonoMakeID, MonoOutputName)),
			TEXT("The Break's mono output is connected")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdge(Builder, StereoMakeID, GetCatMakeFormatVertexName(), StereoBreakID,
			GetCatBreakFormatVertexName())), TEXT("The Make's output is connected")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, StereoMakeID, GetCatMakeFormatVertexName(), MonoBreakID,
			GetCatBreakFormatVertexName());
		ASSERT_THAT(IsTrue(Edge.FromNodeID.IsValid()));
		ASSERT_THAT(IsFalse(GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(), TEXT("No vertex can be retyped")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot BreakBefore = TakeNodeSnapshot(Builder, MonoBreakID);
		const FNodeSnapshot MakeBefore = TakeNodeSnapshot(Builder, StereoMakeID);
		TestRunner->AddExpectedErrorPlain(TEXT("Failed to add edge"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The connection is refused")));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("Every edge stays")));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, MonoBreakID, BreakBefore).IsEmpty(), TEXT("The Break stays mono")));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, StereoMakeID, MakeBefore).IsEmpty(), TEXT("The Make stays stereo")));
	}

	TEST_METHOD(UnconnectedCatBreakWidensToTheProducersFormat)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeCatWiden");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid MakeID = AddNodeOfClass(Builder, GetCatMakeClassName());
		const FGuid BreakID = AddNodeOfClass(Builder, GetCatBreakClassName());
		ASSERT_THAT(IsTrue(MakeID.IsValid() && BreakID.IsValid(), TEXT("The CAT nodes are registered and added")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, MakeID, GetCatMakeFormatVertexName(), EVertexDirection::Output,
			GetCatStereoFormat())));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, BreakID, GetCatBreakFormatVertexName(), EVertexDirection::Input,
			GetCatMonoFormat())));

		const FMetasoundFrontendNodeInterface Before = Builder.FindNode(BreakID)->Interface;
		ASSERT_THAT(AreEqual(1, Before.Outputs.Num(), TEXT("A mono Break has one output")));
		TArray<FGuid> IDsBefore;
		for (const FMetasoundFrontendVertex& Vertex : Before.Inputs)
		{
			IDsBefore.Add(Vertex.VertexID);
		}
		for (const FMetasoundFrontendVertex& Vertex : Before.Outputs)
		{
			IDsBefore.Add(Vertex.VertexID);
		}

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, MakeID, GetCatMakeFormatVertexName(), BreakID, GetCatBreakFormatVertexName());
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, Edge), TEXT("The Break is widened and connected")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge)));

		const FMetasoundFrontendNode* Node = Builder.FindNode(BreakID);
		ASSERT_THAT(AreEqual(GetCatStereoFormat(), FindVertex(Node->Interface.Inputs, GetCatBreakFormatVertexName())->TypeName));
		ASSERT_THAT(AreEqual(2, Node->Interface.Outputs.Num(), TEXT("A stereo Break has two outputs")));
		ASSERT_THAT(IsNull(FindVertex(Node->Interface.Outputs, Before.Outputs[0].Name), TEXT("The mono output is removed")));
		for (const FMetasoundFrontendVertex& Output : Node->Interface.Outputs)
		{
			ASSERT_THAT(IsTrue(Output.VertexID.IsValid() && !IDsBefore.Contains(Output.VertexID),
				FString::Printf(TEXT("The added output %s has a new vertex ID"), *Output.Name.ToString())));
		}
		ASSERT_THAT(IsTrue(FindVertex(Node->Interface.Inputs, GetCatBreakFormatVertexName())->VertexID == Before.Inputs[0].VertexID,
			TEXT("The retyped input keeps its ID")));
		ASSERT_THAT(AreEqual(GetCatStereoFormat(), Builder.FindNodeOutput(MakeID, GetCatMakeFormatVertexName())->TypeName,
			TEXT("The Make keeps its format")));
	}

	// The unset probe produces for a typed consumer, and the caller removed the consumer's earlier edge. The failure after the commit
	// restores the probe from the copy saved before it. The removed edge is the caller's, so it is not restored.
	TEST_METHOD(FailureAfterTheCommitRestoresTheProducer)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeRestoreProducer");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ProducerID = AddProbeNode(Builder);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));

		const FMetasoundFrontendEdge OldEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, OldEdge), TEXT("The consumer's input already has an edge")));
		const FMetasoundFrontendEdge NewEdge = MakeEdge(Builder, ProducerID, GetProbeOutputName(), ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(Builder.RemoveEdgeToNodeInput(ConsumerID, NewEdge.ToVertexID), TEXT("The caller removes the input's edge")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProducerBefore = TakeNodeSnapshot(Builder, ProducerID);
		const FNodeSnapshot ConsumerBefore = TakeNodeSnapshot(Builder, ConsumerID);

		bool bAppliedBeforeTheFailure = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProducerID, &bAppliedBeforeTheFailure]()
		{
			const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(ProducerID, GetProbeOutputName());
			bAppliedBeforeTheFailure |= (Output && (Output->TypeName == GetInt32DataTypeName()));
		});

		ResolveProbeDataTypeAfterInference(Builder, NewEdge, GetInt32DataTypeName());
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, NewEdge), TEXT("The edge is refused after the commit")));
		ASSERT_THAT(IsTrue(bAppliedBeforeTheFailure, TEXT("The producer was set before the failure")));

		const TArray<FString> ProducerDifferences = DiffNodeSnapshot(Builder, ProducerID, ProducerBefore);
		ASSERT_THAT(IsTrue(ProducerDifferences.IsEmpty(), FString::Printf(
			TEXT("The configuration, override, interface with its vertex IDs, and literals equal the saved copy: %s"),
			*JoinLines(ProducerDifferences))));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, ConsumerID, ConsumerBefore).IsEmpty(), TEXT("The consumer is unchanged")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(OldEdge), TEXT("The edge the caller removed stays removed")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(NewEdge)));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("The edges are as the caller left them")));

		ASSERT_THAT(AreEqual(2, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("The commit and the restore each broadcast")));
		for (int32 Index = 0; Index < Recorder.Kinds.Num(); ++Index)
		{
			if (Recorder.Kinds[Index] == TEXT("ConfigurationUpdated"))
			{
				ASSERT_THAT(IsTrue(Recorder.NodeIDs[Index] == ProducerID, TEXT("Both broadcasts name the producer")));
			}
		}
	}

	// GetConnectability accepts the edge and the configuration then refuses to set the data type. Every set runs on a copy before anything is
	// committed, so nothing changes, nothing is broadcast, and one error is logged.
	TEST_METHOD(RefusalBeforeTheCommitChangesNothing)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeRefusal");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ExtraOutputID = AddGraphOutput(Builder, "ExtraOut", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ExtraOutputID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ProbeID, GetProbeExtraOutputName(), ExtraOutputID)),
			TEXT("The probe's Extra is connected")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, ProbeID, GetProbeInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(), TEXT("The edge connects through inference")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot Before = TakeNodeSnapshot(Builder, ProbeID);

		ResetProbeState();
		GetProbeState().bRefuseTrySet = true;
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(TEXT("refused to set"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused")));
		ASSERT_THAT(AreEqual(1, GetProbeState().NumTrySetCalls, TEXT("The setter refused once")));
		ASSERT_THAT(IsTrue(Recorder.Kinds.IsEmpty(), TEXT("Nothing is broadcast")));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ProbeID, Before);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The node is unchanged: %s"), *JoinLines(Differences))));
	}

	// Both vertices retype to the common data type float, the consumer first. The probe producer refuses after the consumer's configuration
	// copy has accepted, and neither node changes, because nothing is committed until every set has succeeded.
	TEST_METHOD(RefusalOfTheSecondVertexCommitsNeither)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeSecondRefusal");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddProbeNode(Builder);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, ProducerID, GetProbeInputName(), EVertexDirection::Input, GetInt32DataTypeName()),
			TEXT("The probe producer is int32")));
		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, ProducerID, GetProbeOutputName(), ConsumerID, GetInputName());
		const FConnectabilityWithInference Connectability = GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference() && (Connectability.InferredVertexDataTypes.Num() == 2)
			&& (Connectability.InferredVertexDataTypes[0].NodeID == ConsumerID) && (Connectability.InferredVertexDataTypes[1].NodeID == ProducerID),
			TEXT("Both vertices take the common data type, the consumer first")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProducerBefore = TakeNodeSnapshot(Builder, ProducerID);
		const FNodeSnapshot ConsumerBefore = TakeNodeSnapshot(Builder, ConsumerID);

		ResetProbeState();
		GetProbeState().bRefuseTrySet = true;
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(TEXT("refused to set"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused")));
		ASSERT_THAT(AreEqual(1, GetProbeState().NumTrySetCalls, TEXT("The producer's setter refused")));
		ASSERT_THAT(IsTrue(Recorder.Kinds.IsEmpty(), TEXT("Nothing is broadcast")));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		const TArray<FString> ProducerDifferences = DiffNodeSnapshot(Builder, ProducerID, ProducerBefore);
		ASSERT_THAT(IsTrue(ProducerDifferences.IsEmpty(), FString::Printf(TEXT("The producer is unchanged: %s"), *JoinLines(ProducerDifferences))));
		const TArray<FString> ConsumerDifferences = DiffNodeSnapshot(Builder, ConsumerID, ConsumerBefore);
		ASSERT_THAT(IsTrue(ConsumerDifferences.IsEmpty(), FString::Printf(TEXT("The consumer is unchanged: %s"), *JoinLines(ConsumerDifferences))));
	}

	// The unconnected probe widens as the CAT Break does: once typed it removes its Extra output and adds an Added output, and the
	// failure comes after. The saved interface is restored whole, so Extra comes back with its vertex ID and Added goes. The graph input
	// already feeds another node, and that edge stays.
	TEST_METHOD(FailureAfterAWideningRetypeRestoresTheRemovedAndAddedVertices)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeWidenRestore");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid OtherID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && OtherID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, ProbeID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bRemoveExtraOutputWhenTyped = true;
			InConfiguration.bAddOutputWhenTyped = true;
		})));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeFromGraphInput(Builder, FloatInputID, OtherID, GetInputName())),
			TEXT("The graph input feeds another node")));

		const FMetasoundFrontendNodeInterface InterfaceBefore = Builder.FindNode(ProbeID)->Interface;
		const FMetasoundFrontendVertex* ExtraBefore = FindVertex(InterfaceBefore.Outputs, GetProbeExtraOutputName());
		ASSERT_THAT(IsNotNull(ExtraBefore, TEXT("The unset probe has its Extra output")));
		ASSERT_THAT(IsNull(FindVertex(InterfaceBefore.Outputs, GetProbeAddedOutputName()), TEXT("The unset probe has no Added output")));
		const FGuid ExtraIDBefore = ExtraBefore->VertexID;

		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, ProbeID, GetProbeInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(), TEXT("The probe can take float")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProbeBefore = TakeNodeSnapshot(Builder, ProbeID);

		bool bWidenedWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProbeID, &bWidenedWhenApplied]()
		{
			const FMetasoundFrontendNode* Node = Builder.FindNode(ProbeID);
			bWidenedWhenApplied |= Node && !FindVertex(Node->Interface.Outputs, GetProbeExtraOutputName())
				&& FindVertex(Node->Interface.Outputs, GetProbeAddedOutputName());
		});

		ResolveProbeDataTypeAfterInference(Builder, Edge, GetInt32DataTypeName());
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused after the commit")));
		ASSERT_THAT(IsTrue(bWidenedWhenApplied, TEXT("The probe was widened when the failure came")));

		const FMetasoundFrontendNode* Node = Builder.FindNode(ProbeID);
		ASSERT_THAT(IsNotNull(Node));
		ASSERT_THAT(IsNull(FindVertex(Node->Interface.Outputs, GetProbeAddedOutputName()), TEXT("The added output is gone")));
		const FMetasoundFrontendVertex* Extra = FindVertex(Node->Interface.Outputs, GetProbeExtraOutputName());
		ASSERT_THAT(IsTrue(Extra && (Extra->VertexID == ExtraIDBefore), TEXT("The removed output is restored with its old ID")));

		const TArray<FString> ProbeDifferences = DiffNodeSnapshot(Builder, ProbeID, ProbeBefore);
		ASSERT_THAT(IsTrue(ProbeDifferences.IsEmpty(), FString::Printf(TEXT("The probe is restored: %s"), *JoinLines(ProbeDifferences))));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge)));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("The edges are as before")));
	}

	// The int32 literal on the probe's input is not FTime's preferred literal type, so the commit drops it when the probe resolves float to
	// FTime, and the restore assigns the saved literals back.
	TEST_METHOD(FailureAfterARetypeRestoresANodeLiteral)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetFloatDataTypeName(), GetTimeDataTypeName()), TEXT("float does not cast to FTime")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeLiteralRestore");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, ProbeID, GetProbeInputName(), EVertexDirection::Input, GetInt32DataTypeName()),
			TEXT("The probe is int32")));

		constexpr int32 LiteralValue = 7;
		FMetasoundFrontendLiteral IntLiteral;
		IntLiteral.Set(LiteralValue);
		const FGuid InputVertexID = Builder.FindNodeInput(ProbeID, GetProbeInputName())->VertexID;
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(ProbeID, InputVertexID, IntLiteral), TEXT("The int32 input takes a literal")));

		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, ProbeID, GetProbeInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(), TEXT("The probe can retype to float")));
		const FNodeSnapshot ProbeBefore = TakeNodeSnapshot(Builder, ProbeID);

		bool bLiteralDroppedWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProbeID, &InputVertexID, &bLiteralDroppedWhenApplied]()
		{
			const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(ProbeID, GetProbeInputName());
			bLiteralDroppedWhenApplied |= Input && (Input->TypeName == GetTimeDataTypeName()) && !Builder.FindNodeInputDefault(ProbeID,
				InputVertexID);
		});

		ResolveProbeDataTypeAfterInference(Builder, Edge, GetTimeDataTypeName());
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused after the commit")));
		ASSERT_THAT(IsTrue(bLiteralDroppedWhenApplied, TEXT("The retype dropped the literal before the failure")));

		const FMetasoundFrontendVertexLiteral* Restored = Builder.FindNodeInputDefault(ProbeID, InputVertexID);
		ASSERT_THAT(IsNotNull(Restored, TEXT("The literal is restored")));
		int32 RestoredValue = 0;
		ASSERT_THAT(IsTrue(Restored->Value.TryGet(RestoredValue) && (RestoredValue == LiteralValue), TEXT("The literal keeps its value")));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ProbeID, ProbeBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The probe is restored: %s"), *JoinLines(Differences))));
	}

	// Both vertices retype to the common data type float, and the probe consumer resolves it to FTime, so the edge fails after the commit and
	// both are restored from their saved copies.
	TEST_METHOD(FailureAfterBothVerticesRetypeRestoresBoth)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeBothRestore");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid ConsumerID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, ConsumerID, GetProbeInputName(), EVertexDirection::Input, GetInt32DataTypeName()),
			TEXT("The probe consumer is int32")));
		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetProbeInputName());
		const FConnectabilityWithInference Connectability = GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference() && (Connectability.InferredVertexDataTypes.Num() == 2),
			TEXT("Both vertices take the common data type")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProducerBefore = TakeNodeSnapshot(Builder, ProducerID);
		const FNodeSnapshot ConsumerBefore = TakeNodeSnapshot(Builder, ConsumerID);

		bool bBothRetypedWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ProducerID, &ConsumerID, &bBothRetypedWhenApplied]()
		{
			const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(ProducerID, GetOutputName());
			const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(ConsumerID, GetProbeInputName());
			bBothRetypedWhenApplied |= Output && Input && (Output->TypeName == GetFloatDataTypeName()) && (Input->TypeName == GetTimeDataTypeName());
		});

		ResolveProbeDataTypeAfterInference(Builder, Edge, GetTimeDataTypeName());
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused after the commit")));
		ASSERT_THAT(IsTrue(bBothRetypedWhenApplied, TEXT("Both vertices were set when the failure came")));

		const TArray<FString> ProducerDifferences = DiffNodeSnapshot(Builder, ProducerID, ProducerBefore);
		ASSERT_THAT(IsTrue(ProducerDifferences.IsEmpty(), FString::Printf(TEXT("The producer is restored: %s"), *JoinLines(ProducerDifferences))));
		const TArray<FString> ConsumerDifferences = DiffNodeSnapshot(Builder, ConsumerID, ConsumerBefore);
		ASSERT_THAT(IsTrue(ConsumerDifferences.IsEmpty(), FString::Printf(TEXT("The consumer is restored: %s"), *JoinLines(ConsumerDifferences))));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("The edges are as before")));
		ASSERT_THAT(AreEqual(4, Recorder.Count(TEXT("ConfigurationUpdated")), TEXT("Each node is committed and restored")));
	}

	// AddEdge adds a valid edge and infers nothing. An edge that needs inference is not valid, so CanAddEdge refuses it.
	TEST_METHOD(AddEdgeStaysStrict)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeStrict");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TypedID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TypedID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));

		const FMetasoundFrontendEdge ValidEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, TypedID, GetInputName());
		ASSERT_THAT(IsTrue(Builder.CanAddEdge(ValidEdge), TEXT("A valid edge can be added")));
		FMetasoundFrontendEdge NewEdge = ValidEdge;
		Builder.AddEdge(MoveTemp(NewEdge));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(ValidEdge), TEXT("AddEdge adds a valid edge")));

		const FMetasoundFrontendEdge InferredEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID, GetInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, InferredEdge).ConnectsByInference(),
			TEXT("The edge connects through inference")));
		const FNodeSnapshot UnsetBefore = TakeNodeSnapshot(Builder, UnsetID);
		ASSERT_THAT(IsFalse(Builder.CanAddEdge(InferredEdge), TEXT("An edge that needs inference cannot be added with AddEdge")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(InferredEdge)));
		const TArray<FString> Differences = DiffNodeSnapshot(Builder, UnsetID, UnsetBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The unset node is unchanged: %s"), *JoinLines(Differences))));
	}

	// The probe's Extra follows its data type and feeds a float graph output. Inference accepts float, and the probe then resolves int32,
	// so the commit retypes Extra and removes its edge. The nodes are restored, and so is the removed edge.
	TEST_METHOD(TryAddEdgeRestoresRemovedEdges)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeRestoreEdges");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ExtraOutputID = AddGraphOutput(Builder, "ExtraOut", GetFloatDataTypeName());
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ExtraOutputID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, ProbeID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bExtraOutputFollowsDataType = true;
		})));
		const FMetasoundFrontendEdge ExtraEdge = MakeEdgeToGraphOutput(Builder, ProbeID, GetProbeExtraOutputName(), ExtraOutputID);
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, ExtraEdge), TEXT("The probe's Extra is connected")));

		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInputID, ProbeID, GetProbeInputName());
		ASSERT_THAT(IsTrue(GetConnectabilityWithInference(Builder, Edge).ConnectsByInference(), TEXT("float keeps the edge on Extra valid")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProbeBefore = TakeNodeSnapshot(Builder, ProbeID);

		bool bExtraEdgeRemovedWhenApplied = false;
		FScopedConfigurationUpdateListener Listener(Builder, [&Builder, &ExtraEdge, &bExtraEdgeRemovedWhenApplied]()
		{
			bExtraEdgeRemovedWhenApplied |= !Builder.ContainsEdge(ExtraEdge);
		});

		ResolveProbeDataTypeAfterInference(Builder, Edge, GetInt32DataTypeName());
		FScopedBuilderEventRecorder Recorder(Builder);
		TestRunner->AddExpectedErrorPlain(TEXT("setting the inferred data types removed edges"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, Edge), TEXT("The edge is refused after the commit")));
		ASSERT_THAT(IsTrue(bExtraEdgeRemovedWhenApplied, TEXT("The commit removed the edge on Extra")));
		ASSERT_THAT(AreEqual(1, Recorder.Count(TEXT("EdgeAdded")), TEXT("Only the removed edge is added back")));

		const TArray<FString> Differences = DiffNodeSnapshot(Builder, ProbeID, ProbeBefore);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The probe is restored: %s"), *JoinLines(Differences))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(ExtraEdge), TEXT("The edge on Extra is restored")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(Edge)));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("The edges are as before")));
	}

	// The consumer's input has an edge, and the new edge from the unset probe replaces it. A failure after the commit restores the probe
	// and the replaced edge. Without the failure, the new edge replaces the old one.
	TEST_METHOD(TryAddEdgeReplacesAndRestoresTheDestinationEdge)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceAddEdgeTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAddEdgeReplaceRestore");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid ProducerID = AddProbeNode(Builder);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));

		const FMetasoundFrontendEdge OldEdge = MakeEdgeFromGraphInput(Builder, FloatInputID, ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, OldEdge), TEXT("The consumer's input already has an edge")));
		const FMetasoundFrontendEdge NewEdge = MakeEdge(Builder, ProducerID, GetProbeOutputName(), ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(NewEdge.FromNodeID.IsValid()));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProducerBefore = TakeNodeSnapshot(Builder, ProducerID);
		const FNodeSnapshot ConsumerBefore = TakeNodeSnapshot(Builder, ConsumerID);

		ResolveProbeDataTypeAfterInference(Builder, NewEdge, GetInt32DataTypeName());
		TestRunner->AddExpectedErrorPlain(GetInvalidAfterCommitError(), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(TryAddEdgeCopy(Builder, NewEdge), TEXT("The edge is refused after the commit")));

		const TArray<FString> ProducerDifferences = DiffNodeSnapshot(Builder, ProducerID, ProducerBefore);
		ASSERT_THAT(IsTrue(ProducerDifferences.IsEmpty(), FString::Printf(TEXT("The producer is restored: %s"), *JoinLines(ProducerDifferences))));
		const TArray<FString> ConsumerDifferences = DiffNodeSnapshot(Builder, ConsumerID, ConsumerBefore);
		ASSERT_THAT(IsTrue(ConsumerDifferences.IsEmpty(), FString::Printf(TEXT("The consumer is unchanged: %s"), *JoinLines(ConsumerDifferences))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(OldEdge), TEXT("The replaced edge is restored")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(NewEdge)));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("The edges are as before")));

		ResetProbeState();
		ASSERT_THAT(IsTrue(TryAddEdgeCopy(Builder, NewEdge), TEXT("The new edge replaces the old one")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(NewEdge)));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(OldEdge), TEXT("The replaced edge is removed")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Builder.FindNodeOutput(ProducerID, GetProbeOutputName())->TypeName,
			TEXT("The producer takes float")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
