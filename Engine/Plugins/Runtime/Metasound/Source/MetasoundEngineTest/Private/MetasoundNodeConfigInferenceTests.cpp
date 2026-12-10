// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundDataReference.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendRegistries.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"

// Covers FMetaSoundFrontendDocumentBuilder::GetConnectability and the inferred data types it reports: the result for an edge that needs no
// inference, the common data type an unset vertex and a retypable vertex with a data type both take, the retype of a typed input with an edge the
// connection replaces, and the refusal of SetNodeInputDefault on an unset vertex.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigInferenceTests
{
	using EConnectable = Frontend::FConnectability::EConnectable;
	using EReason = Frontend::FConnectability::EReason;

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

	static FName GetTriggerDataTypeName()
	{
		return GetMetasoundDataTypeName<FTrigger>();
	}

	static const TCHAR* LexToString(EConnectable InConnectable)
	{
		switch (InConnectable)
		{
			case EConnectable::Yes:
				return TEXT("Yes");

			case EConnectable::YesWithConverterNode:
				return TEXT("YesWithConverterNode");

			case EConnectable::No:
			default:
				return TEXT("No");
		}
	}

	static const TCHAR* LexToString(EReason InReason)
	{
		switch (InReason)
		{
			case EReason::IncompatibleDataTypes:
				return TEXT("IncompatibleDataTypes");

			case EReason::CausesLoop:
				return TEXT("CausesLoop");

			case EReason::IncompatibleAccessTypes:
				return TEXT("IncompatibleAccessTypes");

			case EReason::ConflictsWithExistingEdges:
				return TEXT("ConflictsWithExistingEdges");

			case EReason::None:
			default:
				return TEXT("None");
		}
	}

	static FString Describe(const NodeConfigInferenceFixtures::FConnectabilityWithInference& InConnectability)
	{
		TArray<FString> Inferred;
		for (const Frontend::FInferredVertexInfo& InferredVertex : InConnectability.InferredVertexDataTypes)
		{
			Inferred.Add(FString::Printf(TEXT("%s=%s"), *InferredVertex.VertexName.ToString(), *InferredVertex.DataType.ToString()));
		}
		return FString::Printf(TEXT("%s (reason %s, inferred [%s])"), LexToString(InConnectability.Connectable),
			LexToString(InConnectability.Reason), *FString::Join(Inferred, TEXT(", ")));
	}

	static NodeConfigInferenceFixtures::FConnectabilityWithInference GetInferredConnectability(const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FMetasoundFrontendEdge& InEdge)
	{
		return NodeConfigInferenceFixtures::GetConnectabilityWithInference(InBuilder, InEdge);
	}

	static bool AddEdgeCopy(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge)
	{
		FMetasoundFrontendEdge NewEdge = InEdge;
		return InBuilder.TryAddEdgeWithDataTypeInference(MoveTemp(NewEdge), true);
	}
} // namespace Metasound::Test::NodeConfigInferenceTests

TEST_CLASS(MetasoundNodeConfigInferenceTests, "Audio.Metasound.NodeConfig.Inference")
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

	// An edge that needs no inference reports no inferred data types, and the same result whether or not the caller asks for them. An edge
	// a retype connects reports Yes and the data types, even if a converter could connect it, because a retype comes before a converter.
	TEST_METHOD(AnEdgeThatConnectsAsIsReportsNoInferredDataTypesAndItsFormerResult)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetFloatDataTypeName(), GetTimeDataTypeName()), TEXT("float does not cast to FTime")));
		ASSERT_THAT(IsFalse(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetFloatDataTypeName(), GetTimeDataTypeName()).IsEmpty(),
			TEXT("A converter from float to FTime is registered")));
		ASSERT_THAT(IsTrue(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetTimeDataTypeName(), GetTriggerDataTypeName()).IsEmpty(),
			TEXT("No converter from FTime to a trigger is registered")));

		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAsIs");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid TimeOutputID = AddGraphOutput(Builder, "TimeOut", GetTimeDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		const FGuid TypedFloatID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid TypedTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid ConnectedTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TimeInputID.IsValid() && TimeOutputID.IsValid() && UnsetID.IsValid() && TypedFloatID.IsValid()
			&& TypedTimeID.IsValid() && ConnectedTimeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ConnectedTimeID, GetOutputName(), TimeOutputID)),
			TEXT("The connected FTime node's output carries an edge, so it cannot be retyped")));

		struct FCase
		{
			const TCHAR* Description = TEXT("");
			FMetasoundFrontendEdge Edge;
			EConnectable Expected = EConnectable::No;
			EReason ExpectedReason = EReason::None;
			bool bExpectInference = false;
		};

		const FCase Cases[] =
		{
			{ TEXT("float to a float input"), MakeEdgeFromGraphInput(Builder, FloatInputID, TypedFloatID, GetInputName()),
				EConnectable::Yes, EReason::None, false },
			{ TEXT("float to a connected FTime variant input"), MakeEdgeFromGraphInput(Builder, FloatInputID, ConnectedTimeID, GetInputName()),
				EConnectable::YesWithConverterNode, EReason::None, false },
			{ TEXT("FTime to a trigger input"), MakeEdgeFromGraphInput(Builder, TimeInputID, UnsetID, GetTriggerName()),
				EConnectable::No, EReason::None, false },
			{ TEXT("float to an unset variant input"), MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID, GetInputName()),
				EConnectable::Yes, EReason::None, true },
			{ TEXT("float to an unconnected FTime variant input"), MakeEdgeFromGraphInput(Builder, FloatInputID, TypedTimeID, GetInputName()),
				EConnectable::Yes, EReason::None, true }
		};

		for (const FCase& Case : Cases)
		{
			ASSERT_THAT(IsTrue(Case.Edge.FromNodeID.IsValid(), Case.Description));

			const FConnectabilityWithInference Result = GetInferredConnectability(Builder, Case.Edge);
			ASSERT_THAT(IsTrue((Result.Connectable == Case.Expected) && (Result.Reason == Case.ExpectedReason),
				FString::Printf(TEXT("%s: expected %s with reason %s, got %s"), Case.Description, LexToString(Case.Expected),
				LexToString(Case.ExpectedReason), *Describe(Result))));
			ASSERT_THAT(IsTrue(Result.InferredVertexDataTypes.IsEmpty() != Case.bExpectInference,
				FString::Printf(TEXT("%s: %s"), Case.Description, Case.bExpectInference ? TEXT("data types are inferred") : TEXT("nothing is inferred"))));

			const FConnectability WithoutInferredDataTypes = Builder.GetConnectability(Case.Edge);
			ASSERT_THAT(IsTrue((WithoutInferredDataTypes.Connectable == Result.Connectable) && (WithoutInferredDataTypes.Reason == Result.Reason)
				&& (WithoutInferredDataTypes.PossibleConverterNodeClasses.Num() == Result.PossibleConverterNodeClasses.Num()),
				FString::Printf(TEXT("%s: the result does not depend on asking for the inferred data types"), Case.Description)));
		}
	}

	TEST_METHOD(FloatOutputToAnUnsetVariantInputInfersFloat)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceFloatToUnset");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		const FNodeSnapshot Before = TakeNodeSnapshot(Builder, UnsetID);

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetID,
			GetInputName()));
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), Describe(Connectability)));
		ASSERT_THAT(AreEqual(1, Connectability.InferredVertexDataTypes.Num(), TEXT("Only the unset vertex is set")));
		const FInferredVertexInfo& Inferred = Connectability.InferredVertexDataTypes[0];
		ASSERT_THAT(IsTrue(Inferred.NodeID == UnsetID, TEXT("The inferred node is the edge's ToNodeID, so the vertex is an input")));
		ASSERT_THAT(AreEqual(GetInputName(), Inferred.VertexName, TEXT("The inferred vertex is the edge's input")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Inferred.DataType));
		ASSERT_THAT(IsTrue(Inferred.AccessType == EMetasoundFrontendVertexAccessType::Reference, TEXT("The inferred access type is Reference")));

		const TArray<FString> Differences = DiffNodeSnapshot(Builder, UnsetID, Before);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("Asking changes nothing: %s"), *FString::Join(Differences, TEXT("; ")))));
	}

	TEST_METHOD(UnsupportedDataTypeIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetTimeDataTypeName(), GetFloatDataTypeName()) || IsCastable(GetTimeDataTypeName(), GetInt32DataTypeName()),
			TEXT("FTime casts to neither listed data type")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceUnsupported");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(TimeInputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, MakeEdgeFromGraphInput(Builder, TimeInputID, UnsetID,
			GetInputName()));
		ASSERT_THAT(IsTrue(Connectability.Connectable == EConnectable::No, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.Reason == EReason::IncompatibleDataTypes, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes.IsEmpty()));
	}

	TEST_METHOD(TwoUnsetVerticesAreRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceTwoUnset");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder,
			MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName()));
		ASSERT_THAT(IsTrue(Connectability.Connectable == EConnectable::No, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.Reason == EReason::IncompatibleDataTypes, Describe(Connectability)));
	}

	// The probe's In is accessed by reference while unset and by value once typed, so only its change list reports the access type a
	// set gives it.
	TEST_METHOD(AccessTypeIsTakenFromTheChangeList)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceAccessType");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ReferenceInputID = AddGraphInput(Builder, "ReferenceIn", GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Reference);
		const FGuid ValueInputID = AddGraphInput(Builder, "ValueIn", GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Value);
		const FGuid ProbeID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(ReferenceInputID.IsValid() && ValueInputID.IsValid() && ProbeID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, ProbeID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bTypedInputIsValue = true;
		})));

		const FMetasoundFrontendVertex* ProbeInput = Builder.FindNodeInput(ProbeID, GetProbeInputName());
		ASSERT_THAT(IsNotNull(ProbeInput));
		ASSERT_THAT(IsTrue(ProbeInput->TypeName.IsNone(), TEXT("The probe input starts unset")));
		ASSERT_THAT(IsTrue(Builder.GetNodeInputAccessType(ProbeID, ProbeInput->VertexID) == EMetasoundFrontendVertexAccessType::Reference,
			TEXT("The unset input is accessed by reference")));

		const FConnectabilityWithInference FromReference = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, ReferenceInputID, ProbeID, GetProbeInputName()));
		ASSERT_THAT(IsTrue(FromReference.Connectable == EConnectable::No, Describe(FromReference)));
		ASSERT_THAT(IsTrue(FromReference.Reason == EReason::IncompatibleAccessTypes, Describe(FromReference)));

		const FConnectabilityWithInference FromValue = GetInferredConnectability(Builder, MakeEdgeFromGraphInput(Builder, ValueInputID, ProbeID,
			GetProbeInputName()));
		ASSERT_THAT(IsTrue(FromValue.ConnectsByInference(), Describe(FromValue)));
		ASSERT_THAT(AreEqual(1, FromValue.InferredVertexDataTypes.Num()));
		ASSERT_THAT(IsTrue(FromValue.InferredVertexDataTypes[0].AccessType == EMetasoundFrontendVertexAccessType::Value,
			TEXT("The inferred access type is the change list's")));
	}

	// X.Out feeds the probe's In through inference, and the probe's Extra already feeds X, so the edge would close a loop.
	TEST_METHOD(LoopIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceLoop");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProbeID = AddProbeNode(Builder);
		const FGuid TypedID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(ProbeID.IsValid() && TypedID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdge(Builder, ProbeID, GetProbeExtraOutputName(), TypedID, GetInputName())),
			TEXT("The probe's Extra feeds the typed node")));

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, MakeEdge(Builder, TypedID, GetOutputName(), ProbeID,
			GetProbeInputName()));
		ASSERT_THAT(IsTrue(Connectability.Connectable == EConnectable::No, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.Reason == EReason::CausesLoop, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes.IsEmpty(), TEXT("A refused edge reports no inferred data types")));
	}

	// A set that changes a connected vertex is refused if the edge would turn invalid, and a set that removes a connected vertex is
	// refused outright. The same sets on unconnected vertices, or that keep the edge valid, are accepted.
	TEST_METHOD(RetypeThatWouldInvalidateAnEdgeIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceEdgeConflict");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid IntInputID = AddGraphInput(Builder, "IntIn", GetInt32DataTypeName());
		const FGuid FollowOutputID = AddGraphOutput(Builder, "FollowOut", GetFloatDataTypeName());
		const FGuid RemoveOutputID = AddGraphOutput(Builder, "RemoveOut", GetFloatDataTypeName());
		const FGuid FollowsID = AddProbeNode(Builder);
		const FGuid RemovesID = AddProbeNode(Builder);
		const FGuid RemovesUnconnectedID = AddProbeNode(Builder);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && IntInputID.IsValid() && FollowOutputID.IsValid() && RemoveOutputID.IsValid()
			&& FollowsID.IsValid() && RemovesID.IsValid() && RemovesUnconnectedID.IsValid(), TEXT("Every node is added")));

		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, FollowsID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bExtraOutputFollowsDataType = true;
		})));
		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, RemovesID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bRemoveExtraOutputWhenTyped = true;
		})));
		ASSERT_THAT(IsTrue(EditProbeConfiguration(Builder, RemovesUnconnectedID, [](FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			InConfiguration.bRemoveExtraOutputWhenTyped = true;
		})));

		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, FollowsID, GetProbeExtraOutputName(), FollowOutputID))));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, RemovesID, GetProbeExtraOutputName(), RemoveOutputID))));
		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);

		const FConnectabilityWithInference IntIntoFollows = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, IntInputID, FollowsID, GetProbeInputName()));
		ASSERT_THAT(IsTrue(IntIntoFollows.Connectable == EConnectable::No,
			FString::Printf(TEXT("int32 would retype the connected Extra: %s"), *Describe(IntIntoFollows))));
		ASSERT_THAT(IsTrue(IntIntoFollows.Reason == EReason::ConflictsWithExistingEdges, Describe(IntIntoFollows)));

		const FConnectabilityWithInference FloatIntoFollows = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, FloatInputID, FollowsID, GetProbeInputName()));
		ASSERT_THAT(IsTrue(FloatIntoFollows.ConnectsByInference(),
			FString::Printf(TEXT("float keeps the edge on Extra valid: %s"), *Describe(FloatIntoFollows))));

		const FConnectabilityWithInference IntoRemoves = GetInferredConnectability(Builder, MakeEdgeFromGraphInput(Builder, FloatInputID, RemovesID,
			GetProbeInputName()));
		ASSERT_THAT(IsTrue(IntoRemoves.Connectable == EConnectable::No,
			FString::Printf(TEXT("A set would remove the connected Extra: %s"), *Describe(IntoRemoves))));
		ASSERT_THAT(IsTrue(IntoRemoves.Reason == EReason::ConflictsWithExistingEdges, Describe(IntoRemoves)));

		const FConnectabilityWithInference IntoRemovesUnconnected = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, FloatInputID, RemovesUnconnectedID, GetProbeInputName()));
		ASSERT_THAT(IsTrue(IntoRemovesUnconnected.ConnectsByInference(),
			FString::Printf(TEXT("Removing an unconnected Extra is allowed: %s"), *Describe(IntoRemovesUnconnected))));

		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("Asking removes no edge")));
	}

	// Castable connects as it is, even to a retypable vertex. A retype comes before a converter. A converter comes when no vertex can be
	// retyped. An edge with neither is refused.
	TEST_METHOD(OrderIsCastableThenRetypeThenConverterThenRefuse)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetFloatDataTypeName(), GetTimeDataTypeName()).IsEmpty(),
			TEXT("A converter from float to FTime is registered")));
		ASSERT_THAT(IsTrue(FMetasoundFrontendRegistryContainer::Get()->GetPossibleConverterNodes(GetTimeDataTypeName(), GetTriggerDataTypeName()).IsEmpty(),
			TEXT("No converter from FTime to a trigger is registered")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceOrder");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid TimeInputID = AddGraphInput(Builder, "TimeIn", GetTimeDataTypeName());
		const FGuid TimeOutputID = AddGraphOutput(Builder, "TimeOut", GetTimeDataTypeName());
		const FGuid RetypableFloatID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid RetypableTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid ConnectedTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && TimeInputID.IsValid() && TimeOutputID.IsValid() && RetypableFloatID.IsValid()
			&& RetypableTimeID.IsValid() && ConnectedTimeID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ConnectedTimeID, GetOutputName(), TimeOutputID)),
			TEXT("The connected node's output carries an edge")));

		const FConnectabilityWithInference Castable = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, FloatInputID, RetypableFloatID, GetInputName()));
		ASSERT_THAT(IsTrue(Castable.Connectable == EConnectable::Yes, FString::Printf(TEXT("Castable: %s"), *Describe(Castable))));
		ASSERT_THAT(IsTrue(Castable.InferredVertexDataTypes.IsEmpty(), TEXT("A castable edge retypes nothing")));

		const FConnectabilityWithInference Retype = GetInferredConnectability(Builder, MakeEdgeFromGraphInput(Builder, FloatInputID, RetypableTimeID,
			GetInputName()));
		ASSERT_THAT(IsTrue(Retype.ConnectsByInference(), FString::Printf(TEXT("Retype before converter: %s"),
			*Describe(Retype))));
		ASSERT_THAT(IsTrue((Retype.InferredVertexDataTypes.Num() == 1) && (Retype.InferredVertexDataTypes[0].DataType == GetFloatDataTypeName()),
			Describe(Retype)));
		ASSERT_THAT(IsTrue(Retype.PossibleConverterNodeClasses.IsEmpty(), TEXT("A retype offers no converter")));

		const FConnectabilityWithInference Converter = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, FloatInputID, ConnectedTimeID, GetInputName()));
		ASSERT_THAT(IsTrue(Converter.Connectable == EConnectable::YesWithConverterNode, FString::Printf(TEXT("Converter: %s"),
			*Describe(Converter))));
		ASSERT_THAT(IsTrue(Converter.InferredVertexDataTypes.IsEmpty()));

		const FConnectabilityWithInference Refused = GetInferredConnectability(Builder,
			MakeEdgeFromGraphInput(Builder, TimeInputID, UnsetID, GetTriggerName()));
		ASSERT_THAT(IsTrue(Refused.Connectable == EConnectable::No, FString::Printf(TEXT("Refused: %s"), *Describe(Refused))));
	}

	// Both vertices have data types and are unconnected. The producer could take FTime as well, but the consumer adapts first.
	TEST_METHOD(ConsumerAdoptsTheProducersDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceConsumerAdopts");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::AnyVertex, GetFloatDataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder,
			MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName()));
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), Describe(Connectability)));
		ASSERT_THAT(AreEqual(1, Connectability.InferredVertexDataTypes.Num(), Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes[0].NodeID == ConsumerID, TEXT("The consumer is the vertex set")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Connectability.InferredVertexDataTypes[0].DataType, TEXT("The consumer takes the producer's data type")));
	}

	// Neither vertex lists the other's data type, so both take the first data type in the consumer's list the producer also lists.
	TEST_METHOD(BothRetypablePickTheFirstCommonDataTypeInTheConsumersList)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetTimeDataTypeName(), GetFloatDataTypeName()) || IsCastable(GetTimeDataTypeName(), GetInt32DataTypeName()),
			TEXT("FTime casts to neither data type the consumer lists")));
		ASSERT_THAT(IsFalse(IsCastable(GetFloatDataTypeName(), GetInt32DataTypeName()), TEXT("float does not cast to int32")));
		ASSERT_THAT(IsTrue(GetVariantDataTypes(ETestNode::UnsetVariant)[0] == GetFloatDataTypeName(), TEXT("The consumer lists float first")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceCommonDataType");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, GetInt32DataTypeName());
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName());

		TArray<FString> Results;
		for (int32 Run = 0; Run < 3; ++Run)
		{
			const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, Edge);
			ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), Describe(Connectability)));
			ASSERT_THAT(AreEqual(2, Connectability.InferredVertexDataTypes.Num(), TEXT("Both vertices are set")));
			const FInferredVertexInfo& ConsumerDataType = Connectability.InferredVertexDataTypes[0];
			const FInferredVertexInfo& ProducerDataType = Connectability.InferredVertexDataTypes[1];
			ASSERT_THAT(IsTrue(ConsumerDataType.NodeID == ConsumerID, TEXT("The consumer comes first")));
			ASSERT_THAT(IsTrue(ProducerDataType.NodeID == ProducerID, TEXT("The producer, the edge's FromNodeID, comes second")));
			ASSERT_THAT(AreEqual(GetOutputName(), ProducerDataType.VertexName));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ConsumerDataType.DataType));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ProducerDataType.DataType));
			Results.Add(Describe(Connectability));
		}

		ASSERT_THAT(IsTrue((Results[0] == Results[1]) && (Results[1] == Results[2]), TEXT("Repeated runs agree")));
	}

	// An unset consumer cannot take the producer's int32, so a typed producer with no edge on its variant is retyped too: both take the
	// one data type the two lists share.
	TEST_METHOD(AnUnsetConsumerAndATypedRetypableProducerTakeTheFirstCommonDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetInt32DataTypeName(), GetFloatDataTypeName()) || IsCastable(GetInt32DataTypeName(), GetTimeDataTypeName()),
			TEXT("int32 casts to neither data type the consumer lists")));
		const TArray<FName> ConsumerDataTypes = GetVariantDataTypes(ETestNode::FloatTimeVariant);
		const TArray<FName> ProducerDataTypes = GetVariantDataTypes(ETestNode::UnsetVariant);
		const TArray<FName> SharedDataTypes = ConsumerDataTypes.FilterByPredicate([&ProducerDataTypes](const FName& InDataType)
		{
			return ProducerDataTypes.Contains(InDataType);
		});
		ASSERT_THAT(IsTrue((SharedDataTypes.Num() == 1) && (SharedDataTypes[0] == GetFloatDataTypeName()), TEXT("The two lists share float only")));

		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceUnsetCommonDataType");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, GetInt32DataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, NAME_None);
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendVertex* ConsumerInput = Builder.FindNodeInput(ConsumerID, GetInputName());
		ASSERT_THAT(IsTrue(ConsumerInput && ConsumerInput->TypeName.IsNone(), TEXT("The consumer starts unset")));
		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName());

		TArray<FString> Results;
		for (int32 Run = 0; Run < 3; ++Run)
		{
			const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, Edge);
			ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), Describe(Connectability)));
			ASSERT_THAT(AreEqual(2, Connectability.InferredVertexDataTypes.Num(), TEXT("Both vertices are set")));
			const FInferredVertexInfo& ConsumerDataType = Connectability.InferredVertexDataTypes[0];
			const FInferredVertexInfo& ProducerDataType = Connectability.InferredVertexDataTypes[1];
			ASSERT_THAT(IsTrue(ConsumerDataType.NodeID == ConsumerID, TEXT("The consumer comes first")));
			ASSERT_THAT(IsTrue(ProducerDataType.NodeID == ProducerID, TEXT("The producer comes second")));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ConsumerDataType.DataType));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ProducerDataType.DataType));
			Results.Add(Describe(Connectability));
		}
		ASSERT_THAT(IsTrue((Results[0] == Results[1]) && (Results[1] == Results[2]), TEXT("Repeated runs agree")));

		ASSERT_THAT(IsTrue(AddEdgeCopy(Builder, Edge), TEXT("The edge is added through inference")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The document holds the edge")));
		for (const FGuid& NodeID : { ProducerID, ConsumerID })
		{
			const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(NodeID, GetInputName());
			const FMetasoundFrontendVertex* Output = Builder.FindNodeOutput(NodeID, GetOutputName());
			ASSERT_THAT(IsNotNull(Input, TEXT("Each node keeps its variant input")));
			ASSERT_THAT(IsNotNull(Output, TEXT("Each node keeps its variant output")));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Input->TypeName, TEXT("The input takes float")));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Output->TypeName, TEXT("The output takes float")));
		}
	}

	// The same pair, with an edge on the producer's variant: the producer is not retypable, so the connection is refused and nothing
	// changes.
	TEST_METHOD(AnUnsetConsumerNeverRetypesATypedProducerWhoseVariantCarriesAnEdge)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceUnsetCommonDataTypeConnected");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid ProducerID = AddFixtureNode(Builder, ETestNode::UnsetVariant, GetInt32DataTypeName());
		const FGuid ConsumerID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, NAME_None);
		const FGuid IntOutputID = AddGraphOutput(Builder, "IntOut", GetInt32DataTypeName());
		ASSERT_THAT(IsTrue(ProducerID.IsValid() && ConsumerID.IsValid() && IntOutputID.IsValid(), TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(AddValidEdge(Builder, MakeEdgeToGraphOutput(Builder, ProducerID, GetOutputName(), IntOutputID)),
			TEXT("The producer's output carries an edge")));

		const TArray<FMetasoundFrontendEdge> EdgesBefore = GetSortedEdges(Builder);
		const FNodeSnapshot ProducerBefore = TakeNodeSnapshot(Builder, ProducerID);
		const FNodeSnapshot ConsumerBefore = TakeNodeSnapshot(Builder, ConsumerID);
		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, ProducerID, GetOutputName(), ConsumerID, GetInputName());

		const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.Connectable == EConnectable::No, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.Reason == EReason::ConflictsWithExistingEdges, Describe(Connectability)));
		ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes.IsEmpty(), TEXT("A refused edge reports no inferred data types")));

		TestRunner->AddExpectedErrorPlain(TEXT("setting the data type of a vertex would change or remove a vertex that has an edge"),
			EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(AddEdgeCopy(Builder, Edge), TEXT("AddEdge refuses")));
		ASSERT_THAT(IsTrue(GetSortedEdges(Builder) == EdgesBefore, TEXT("No edge changes")));
		const TArray<FString> ProducerDifferences = DiffNodeSnapshot(Builder, ProducerID, ProducerBefore);
		ASSERT_THAT(IsTrue(ProducerDifferences.IsEmpty(), FString::Printf(TEXT("The producer is unchanged: %s"),
			*FString::Join(ProducerDifferences, TEXT("; ")))));
		const TArray<FString> ConsumerDifferences = DiffNodeSnapshot(Builder, ConsumerID, ConsumerBefore);
		ASSERT_THAT(IsTrue(ConsumerDifferences.IsEmpty(), FString::Printf(TEXT("The consumer is unchanged: %s"),
			*FString::Join(ConsumerDifferences, TEXT("; ")))));
	}

	// Every kind of inference the probe takes part in, as a consumer, a producer, and one of two vertices with data types, asks only
	// CanSetVertexDataType.
	TEST_METHOD(HoverCallsCanSetAndNeverTrySet)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceHover");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid FloatInputID = AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		const FGuid UnsetProbeID = AddProbeNode(Builder);
		const FGuid TypedProbeID = AddProbeNode(Builder);
		const FGuid TypedFloatID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetFloatDataTypeName());
		const FGuid TypedTimeID = AddFixtureNode(Builder, ETestNode::FloatTimeVariant, GetTimeDataTypeName());
		ASSERT_THAT(IsTrue(FloatInputID.IsValid() && UnsetProbeID.IsValid() && TypedProbeID.IsValid() && TypedFloatID.IsValid()
			&& TypedTimeID.IsValid(),
			TEXT("Every node is added")));
		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, TypedProbeID, GetProbeInputName(), EVertexDirection::Input, GetInt32DataTypeName())));
		const FNodeSnapshot UnsetBefore = TakeNodeSnapshot(Builder, UnsetProbeID);
		const FNodeSnapshot TypedBefore = TakeNodeSnapshot(Builder, TypedProbeID);

		ResetProbeState();
		const FMetasoundFrontendEdge Edges[] =
		{
			MakeEdgeFromGraphInput(Builder, FloatInputID, UnsetProbeID, GetProbeInputName()),
			MakeEdge(Builder, UnsetProbeID, GetProbeOutputName(), TypedFloatID, GetInputName()),
			MakeEdge(Builder, TypedProbeID, GetProbeOutputName(), TypedTimeID, GetInputName())
		};
		for (const FMetasoundFrontendEdge& Edge : Edges)
		{
			const FConnectabilityWithInference Connectability = GetInferredConnectability(Builder, Edge);
			ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), Describe(Connectability)));
		}

		ASSERT_THAT(IsTrue(GetProbeState().NumCanSetCalls >= static_cast<int32>(UE_ARRAY_COUNT(Edges)),
			TEXT("Every inference asks CanSetVertexDataType")));
		ASSERT_THAT(AreEqual(0, GetProbeState().NumTrySetCalls, TEXT("Hover never calls TrySetVertexDataType")));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, UnsetProbeID, UnsetBefore).IsEmpty(), TEXT("The unset probe is unchanged")));
		ASSERT_THAT(IsTrue(DiffNodeSnapshot(Builder, TypedProbeID, TypedBefore).IsEmpty(), TEXT("The typed probe is unchanged")));
	}

	TEST_METHOD(SetNodeInputDefaultFailsOnAnUnsetVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::NodeConfigInferenceTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedInferencePatchBuilder PatchBuilder("NodeConfigInferenceUnsetDefault");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid NodeID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(NodeID.IsValid(), TEXT("The unset variant node is added")));
		const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(NodeID, GetInputName());
		ASSERT_THAT(IsNotNull(Input, TEXT("The node has the variant input")));
		ASSERT_THAT(IsTrue(Input->TypeName.IsNone(), TEXT("The variant input starts unset")));
		const FGuid InputID = Input->VertexID;

		FMetasoundFrontendLiteral FloatLiteral;
		FloatLiteral.Set(0.5f);
		TestRunner->AddExpectedErrorPlain(TEXT("the input has no data type. Set or infer its data type first."), EAutomationExpectedErrorFlags::Contains,
			1);
		ASSERT_THAT(IsFalse(Builder.SetNodeInputDefault(NodeID, InputID, FloatLiteral), TEXT("An unset input takes no default")));
		ASSERT_THAT(IsNull(Builder.FindNodeInputDefault(NodeID, InputID), TEXT("No literal is stored")));

		const FMetasoundFrontendVertex* Trigger = Builder.FindNodeInput(NodeID, GetTriggerName());
		ASSERT_THAT(IsNotNull(Trigger));
		FMetasoundFrontendLiteral BoolLiteral;
		BoolLiteral.Set(true);
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, Trigger->VertexID, BoolLiteral),
			TEXT("A typed input on the same node takes a default")));

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, GetInputName(), EVertexDirection::Input, GetFloatDataTypeName())));
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, InputID, FloatLiteral), TEXT("Once typed, the input takes a default")));
		const FMetasoundFrontendVertexLiteral* Stored = Builder.FindNodeInputDefault(NodeID, InputID);
		ASSERT_THAT(IsTrue(Stored && (Stored->Value == FloatLiteral), TEXT("The literal is stored")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
