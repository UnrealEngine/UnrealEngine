// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundPolymorphicTestNodeFixtures.h"

// Covers data type inference between nodes whose configurations answer Polymorphic, PolymorphicConcrete, and Listed over CAT
// data types: adopting a connected data type, and the common data type step when neither vertex can adopt the other's.

namespace Metasound::Test::NodeConfigPolymorphicInferenceTests
{
	namespace InferenceFixtures = Metasound::Test::NodeConfigInferenceFixtures;
	namespace PolymorphicFixtures = Metasound::Test::PolymorphicTestNodeFixtures;
	using PolymorphicFixtures::ETestNode;

	static const FName CatAmbisonics("Cat:Ambisonics");
	static const FName CatAmbisonicsOrder1("Cat:AmbisonicsOrder1");
	static const FName CatAmbisonicsOrder2("Cat:AmbisonicsOrder2");
	static const FName CatMono1Dot0("Cat:Mono1Dot0");

	// Adds a test node, and sets its shared data type through its configuration unless InDataType is NAME_None.
	static FGuid AddTestNode(FMetaSoundFrontendDocumentBuilder& InBuilder, ETestNode InNode, FName InDataType)
	{
		const FGuid NodeID = InferenceFixtures::AddNodeOfClass(InBuilder, PolymorphicFixtures::GetClassName(InNode));
		if (!NodeID.IsValid() || InDataType.IsNone())
		{
			return NodeID;
		}

		const bool bSet = InferenceFixtures::SetDataTypeThroughConfiguration(InBuilder, NodeID, PolymorphicFixtures::GetInputName(),
			EVertexDirection::Input, InDataType);
		return bSet ? NodeID : FGuid();
	}

	static FName GetInputDataType(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeInput(InNodeID, PolymorphicFixtures::GetInputName());
		return Vertex ? Vertex->TypeName : FName();
	}

	static FName GetOutputDataType(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeOutput(InNodeID, PolymorphicFixtures::GetOutputName());
		return Vertex ? Vertex->TypeName : FName();
	}

	static FMetasoundFrontendEdge MakeEdge(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InSourceID,
		const FGuid& InDestinationID)
	{
		return InferenceFixtures::MakeEdge(InBuilder, InSourceID, PolymorphicFixtures::GetOutputName(), InDestinationID,
			PolymorphicFixtures::GetInputName());
	}

	// The data type the connectability check infers for the node's vertex, or NAME_None if it infers none for that node.
	static FName FindInferredDataType(const InferenceFixtures::FConnectabilityWithInference& InConnectability, const FGuid& InNodeID)
	{
		const Frontend::FInferredVertexInfo* Inferred = InConnectability.InferredVertexDataTypes.FindByPredicate(
			[&InNodeID](const Frontend::FInferredVertexInfo& InInferred)
			{
				return InInferred.NodeID == InNodeID;
			});
		return Inferred ? Inferred->DataType : FName();
	}
} // namespace Metasound::Test::NodeConfigPolymorphicInferenceTests

TEST_CLASS(MetasoundNodeConfigPolymorphicInferenceTests, "Audio.Metasound.NodeConfig.Inference.Polymorphic")
{
	TUniquePtr<Metasound::Test::PolymorphicTestNodeFixtures::FScopedTestNodes> TestNodes;

	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
		TestNodes = MakeUnique<Metasound::Test::PolymorphicTestNodeFixtures::FScopedTestNodes>();
	}

	AFTER_EACH()
	{
		TestNodes.Reset();
	}

	// Mono cannot connect to Ambisonics Order 2, the Ambisonics tree cannot take mono, and the listed source cannot produce Ambisonics Order 2. The common
	// data type step keeps the list's order and takes its first data type inside the Ambisonics tree.
	TEST_METHOD(ListedByPolymorphicTakesTheFirstListedDataTypeInTheTree)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicListed");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::ListedMonoAmbisonics, CatMono1Dot0);
		const FGuid DestinationID = AddTestNode(Builder, ETestNode::PolymorphicConcreteAmbisonics, CatAmbisonicsOrder2);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && DestinationID.IsValid(), TEXT("Both nodes are added with their data types")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, DestinationID);
		const InferenceFixtures::FConnectabilityWithInference Connectability = InferenceFixtures::GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), TEXT("The edge connects by inference")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(Connectability, SourceID), TEXT("The source takes Ambisonics Order 1")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(Connectability, DestinationID), TEXT("The destination takes Ambisonics Order 1")));

		FMetasoundFrontendEdge EdgeToAdd = Edge;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(EdgeToAdd), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge is added")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, GetOutputDataType(Builder, SourceID)));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, GetInputDataType(Builder, DestinationID)));
	}

	// An abstract Ambisonics source cannot feed a concrete input, and the Ambisonics tree cannot produce mono. Neither set lists its data types,
	// so the common data type is the default of the narrower base, Cat:Ambisonics.
	TEST_METHOD(PolymorphicByPolymorphicConcreteTakesTheNarrowerBasesDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicNarrower");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::PolymorphicAmbisonics, CatAmbisonics);
		const FGuid DestinationID = AddTestNode(Builder, ETestNode::PolymorphicConcreteCat, CatMono1Dot0);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && DestinationID.IsValid(), TEXT("Both nodes are added with their data types")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, DestinationID);
		const InferenceFixtures::FConnectabilityWithInference Connectability = InferenceFixtures::GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsTrue(Connectability.ConnectsByInference(), TEXT("The edge connects by inference")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(Connectability, SourceID), TEXT("The source takes Ambisonics Order 1")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(Connectability, DestinationID), TEXT("The destination takes Ambisonics Order 1")));

		FMetasoundFrontendEdge EdgeToAdd = Edge;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(EdgeToAdd), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge is added")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, GetOutputDataType(Builder, SourceID)));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, GetInputDataType(Builder, DestinationID)));
	}

	// The Ambisonics tree and a mono-only list share no data type, so inference finds none and changes nothing.
	TEST_METHOD(DisjointDataTypeSetsFindNoCommonDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicDisjoint");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::PolymorphicConcreteAmbisonics, CatAmbisonicsOrder1);
		const FGuid DestinationID = AddTestNode(Builder, ETestNode::ListedMono, CatMono1Dot0);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && DestinationID.IsValid(), TEXT("Both nodes are added with their data types")));

		const FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, DestinationID);
		const InferenceFixtures::FConnectabilityWithInference Connectability = InferenceFixtures::GetConnectabilityWithInference(Builder, Edge);
		ASSERT_THAT(IsFalse(Connectability.ConnectsByInference(), TEXT("The edge does not connect by inference")));
		ASSERT_THAT(IsTrue(Connectability.InferredVertexDataTypes.IsEmpty(), TEXT("No data type is inferred")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, GetOutputDataType(Builder, SourceID), TEXT("The source keeps its data type")));
		ASSERT_THAT(AreEqual(CatMono1Dot0, GetInputDataType(Builder, DestinationID), TEXT("The destination keeps its data type")));
	}

	TEST_METHOD(UnsetDestinationAdoptsATypedPolymorphicSource)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicUnsetDestination");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::PolymorphicConcreteCat, CatAmbisonicsOrder2);
		const FGuid DestinationID = AddTestNode(Builder, ETestNode::PolymorphicConcreteAmbisonics, NAME_None);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && DestinationID.IsValid(), TEXT("Both nodes are added")));
		ASSERT_THAT(IsTrue(GetInputDataType(Builder, DestinationID).IsNone(), TEXT("The destination starts unset")));

		FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, DestinationID);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge is added")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder2, GetInputDataType(Builder, DestinationID), TEXT("The destination adopts Ambisonics Order 2")));
	}

	TEST_METHOD(UnsetSourceAdoptsATypedPolymorphicDestination)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicUnsetSource");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::PolymorphicConcreteAmbisonics, NAME_None);
		const FGuid DestinationID = AddTestNode(Builder, ETestNode::PolymorphicConcreteCat, CatAmbisonicsOrder2);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && DestinationID.IsValid(), TEXT("Both nodes are added")));

		FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, DestinationID);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge is added")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder2, GetOutputDataType(Builder, SourceID), TEXT("The source adopts Ambisonics Order 2")));
	}

	// A Polymorphic input takes an abstract source data type as it is. A PolymorphicConcrete input cannot, so the common data type step
	// retypes both vertices to the default of Cat:Ambisonics instead, until the source carries an edge that the retype would change.
	TEST_METHOD(OnlyAPolymorphicInputAdoptsAnAbstractSource)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicInferenceTests;

		ASSERT_THAT(IsTrue(TestNodes->IsRegistered(), TEXT("The test nodes are registered")));
		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigPolymorphicAbstractSource");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid SourceID = AddTestNode(Builder, ETestNode::PolymorphicAmbisonics, CatAmbisonics);
		const FGuid PolymorphicID = AddTestNode(Builder, ETestNode::PolymorphicCat, NAME_None);
		const FGuid ConcreteID = AddTestNode(Builder, ETestNode::PolymorphicConcreteCat, NAME_None);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && PolymorphicID.IsValid() && ConcreteID.IsValid(), TEXT("Every node is added")));

		const InferenceFixtures::FConnectabilityWithInference ToConcrete =
			InferenceFixtures::GetConnectabilityWithInference(Builder, MakeEdge(Builder, SourceID, ConcreteID));
		ASSERT_THAT(IsTrue(ToConcrete.ConnectsByInference(), TEXT("The concrete input connects through the common data type")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(ToConcrete, SourceID), TEXT("The source takes Ambisonics Order 1")));
		ASSERT_THAT(AreEqual(CatAmbisonicsOrder1, FindInferredDataType(ToConcrete, ConcreteID), TEXT("The concrete input takes Ambisonics Order 1")));

		FMetasoundFrontendEdge Edge = MakeEdge(Builder, SourceID, PolymorphicID);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge to the Polymorphic input is added")));
		ASSERT_THAT(AreEqual(CatAmbisonics, GetInputDataType(Builder, PolymorphicID), TEXT("The input takes the abstract data type")));

		const InferenceFixtures::FConnectabilityWithInference ToConcreteAfter =
			InferenceFixtures::GetConnectabilityWithInference(Builder, MakeEdge(Builder, SourceID, ConcreteID));
		ASSERT_THAT(IsFalse(ToConcreteAfter.ConnectsByInference(), TEXT("The connected source can no longer be retyped")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
