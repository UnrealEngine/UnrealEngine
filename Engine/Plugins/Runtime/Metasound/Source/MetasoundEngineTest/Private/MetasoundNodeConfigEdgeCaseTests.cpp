// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendNodeTemplateRegistry.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundPrimitives.h"
#include "MetasoundDataTypeSupportTestFixtures.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateReroute.h"

#if WITH_EDITORONLY_DATA

namespace Metasound::Test::NodeConfigEdgeCaseTests
{
	namespace InferenceFixtures = Metasound::Test::NodeConfigInferenceFixtures;
	namespace DataTypeSupportFixtures = Metasound::Test::DataTypeSupportFixtures;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetRerouteVertexName()
	{
		return "Value";
	}

	// A reroute created from a float pin and connected to nothing.
	static FGuid AddDanglingFloatReroute(FMetaSoundFrontendDocumentBuilder& InBuilder)
	{
		const Frontend::INodeTemplate* Template =
			Frontend::INodeTemplateRegistry::Get().FindTemplate(Frontend::FRerouteNodeTemplate::GetRegistryKey());
		if (!Template)
		{
			return FGuid();
		}

		FNodeTemplateGenerateInterfaceParams Params;
		Params.InputsToConnect.Add(GetFloatDataTypeName());
		Params.OutputsToConnect.Add(GetFloatDataTypeName());
		const FMetasoundFrontendNode* Node = InBuilder.AddNodeByTemplate(*Template, MoveTemp(Params));
		return Node ? Node->GetID() : FGuid();
	}

	static FName FindVertexDataType(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InVertexName,
		EVertexDirection InDirection)
	{
		const FMetasoundFrontendVertex* Vertex = (InDirection == EVertexDirection::Input)
			? InBuilder.FindNodeInput(InNodeID, InVertexName)
			: InBuilder.FindNodeOutput(InNodeID, InVertexName);
		return Vertex ? Vertex->TypeName : FName();
	}
} // namespace Metasound::Test::NodeConfigEdgeCaseTests

TEST_CLASS(MetasoundNodeConfigDanglingRerouteTests, "Audio.Metasound.NodeConfig.EdgeCases.DanglingReroute")
{
	// A dangling reroute resolves its access type from the nodes routed through it, and none are. Both a reference and a value
	// variant vertex take its data type.
	TEST_METHOD(DanglingRerouteOutputConnectsToAnUnsetVariantInput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigEdgeCaseTests;

		DataTypeSupportFixtures::FScopedTestNodes TestNodes;
		ASSERT_THAT(IsTrue(TestNodes.IsRegistered(), TEXT("The value access variant node is registered")));
		DataTypeSupportFixtures::FScopedReregisteredTestNode ReferenceVariant(true);
		ASSERT_THAT(IsTrue(ReferenceVariant.IsRegistered(), TEXT("The reference access variant node is registered")));

		using DataTypeSupportFixtures::ETestNode;
		for (const ETestNode TestNode : { ETestNode::Reregistered, ETestNode::ValueAccessVariant })
		{
			const FString Description = DataTypeSupportFixtures::GetClassName(TestNode).ToString();
			InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigDanglingRerouteToVariant");
			ASSERT_THAT(IsTrue(Patch.IsValid()));
			FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

			const FGuid RerouteID = AddDanglingFloatReroute(Builder);
			const FGuid VariantID = InferenceFixtures::AddNodeOfClass(Builder, DataTypeSupportFixtures::GetClassName(TestNode));
			ASSERT_THAT(IsTrue(RerouteID.IsValid() && VariantID.IsValid(), FString::Printf(TEXT("%s: the nodes are added"), *Description)));
			ASSERT_THAT(IsTrue(FindVertexDataType(Builder, VariantID, DataTypeSupportFixtures::GetInputName(), EVertexDirection::Input).IsNone(),
				FString::Printf(TEXT("%s: the variant input starts unset"), *Description)));

			FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, RerouteID, GetRerouteVertexName(), VariantID,
				DataTypeSupportFixtures::GetInputName());
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			ASSERT_THAT(IsTrue(bAdded, FString::Printf(TEXT("%s: the edge is added"), *Description)));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FindVertexDataType(Builder, VariantID, DataTypeSupportFixtures::GetInputName(),
				EVertexDirection::Input), FString::Printf(TEXT("%s: the variant input takes the reroute's data type"), *Description)));
		}
	}

	TEST_METHOD(UnsetVariantOutputConnectsToADanglingRerouteInput)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigEdgeCaseTests;

		DataTypeSupportFixtures::FScopedTestNodes TestNodes;
		ASSERT_THAT(IsTrue(TestNodes.IsRegistered(), TEXT("The value access variant node is registered")));
		DataTypeSupportFixtures::FScopedReregisteredTestNode ReferenceVariant(true);
		ASSERT_THAT(IsTrue(ReferenceVariant.IsRegistered(), TEXT("The reference access variant node is registered")));

		using DataTypeSupportFixtures::ETestNode;
		for (const ETestNode TestNode : { ETestNode::Reregistered, ETestNode::ValueAccessVariant })
		{
			const FString Description = DataTypeSupportFixtures::GetClassName(TestNode).ToString();
			InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigVariantToDanglingReroute");
			ASSERT_THAT(IsTrue(Patch.IsValid()));
			FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

			const FGuid VariantID = InferenceFixtures::AddNodeOfClass(Builder, DataTypeSupportFixtures::GetClassName(TestNode));
			const FGuid RerouteID = AddDanglingFloatReroute(Builder);
			ASSERT_THAT(IsTrue(RerouteID.IsValid() && VariantID.IsValid(), FString::Printf(TEXT("%s: the nodes are added"), *Description)));
			ASSERT_THAT(IsTrue(FindVertexDataType(Builder, VariantID, DataTypeSupportFixtures::GetOutputName(), EVertexDirection::Output).IsNone(),
				FString::Printf(TEXT("%s: the variant output starts unset"), *Description)));

			FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdge(Builder, VariantID,DataTypeSupportFixtures::GetOutputName(), RerouteID,
				GetRerouteVertexName());
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			ASSERT_THAT(IsTrue(bAdded, FString::Printf(TEXT("%s: the edge is added"), *Description)));
			ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FindVertexDataType(Builder, VariantID, DataTypeSupportFixtures::GetOutputName(),
				EVertexDirection::Output), FString::Printf(TEXT("%s: the variant output takes the reroute's data type"), *Description)));
		}
	}
};

TEST_CLASS(MetasoundNodeConfigUnsetRegistrationTests, "Audio.Metasound.NodeConfig.EdgeCases.UnsetRegistration")
{
	// A variant vertex has no data type until a node selects one, so the class registers with unset vertices.
	TEST_METHOD(ClassRegisteredWithAnUnsetVertexPresentsItUnset)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigEdgeCaseTests;

		DataTypeSupportFixtures::FScopedReregisteredTestNode VariantNode(true);
		ASSERT_THAT(IsTrue(VariantNode.IsRegistered(), TEXT("The class registers")));

		const Frontend::FNodeClassRegistryKey Key = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Reregistered);
		FMetasoundFrontendClass RegisteredClass;
		ASSERT_THAT(IsTrue(Frontend::INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(Key, RegisteredClass),
			TEXT("The registry holds the class")));

		const FMetasoundFrontendClassInterface& DefaultInterface = RegisteredClass.GetDefaultInterface();
		ASSERT_THAT(AreEqual(1, DefaultInterface.Inputs.Num()));
		ASSERT_THAT(AreEqual(1, DefaultInterface.Outputs.Num()));
		ASSERT_THAT(IsTrue(DefaultInterface.Inputs[0].TypeName.IsNone(), TEXT("The class input has no data type")));
		ASSERT_THAT(IsTrue(DefaultInterface.Outputs[0].TypeName.IsNone(), TEXT("The class output has no data type")));

		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			Frontend::INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(Key);
		const FMetaSoundDynamicInterfaceNodeConfiguration* DynamicConfiguration =
			Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsNotNull(DynamicConfiguration, TEXT("The registry creates a dynamic interface configuration")));
		ASSERT_THAT(IsTrue(DynamicConfiguration->VariantSelections.IsEmpty(), TEXT("The configuration selects no data type")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(FMetaSoundFrontendDocumentBuilder::CanSetClassVertexToConnect(Key, EVertexDirection::Input,
			GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Reference), TEXT("The unset input can take a listed data type")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	TEST_METHOD(NodeOfAClassWithAnUnsetVertexStartsUnsetAndTakesADataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigEdgeCaseTests;

		DataTypeSupportFixtures::FScopedReregisteredTestNode VariantNode(true);
		ASSERT_THAT(IsTrue(VariantNode.IsRegistered(), TEXT("The class registers")));

		InferenceFixtures::FScopedInferencePatchBuilder Patch("NodeConfigUnsetRegistration");
		ASSERT_THAT(IsTrue(Patch.IsValid()));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		const FGuid NodeID =
			InferenceFixtures::AddNodeOfClass(Builder, DataTypeSupportFixtures::GetClassName(DataTypeSupportFixtures::ETestNode::Reregistered));
		const FMetasoundFrontendNode* Node = Builder.FindNode(NodeID);
		ASSERT_THAT(IsNotNull(Node, TEXT("The node is added")));
		ASSERT_THAT(IsNotNull(Metasound::Test::NodeConfigDataTypeApiFixtures::FindUnsetVertex(*Node), TEXT("The node starts with unset vertices")));

		const FGuid InputNodeID = InferenceFixtures::AddGraphInput(Builder, "FloatIn", GetFloatDataTypeName());
		FMetasoundFrontendEdge Edge = InferenceFixtures::MakeEdgeFromGraphInput(Builder, InputNodeID, NodeID, DataTypeSupportFixtures::GetInputName());
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(Edge), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("A float graph input connects")));

		Node = Builder.FindNode(NodeID);
		ASSERT_THAT(IsNotNull(Node));
		ASSERT_THAT(IsNull(Metasound::Test::NodeConfigDataTypeApiFixtures::FindUnsetVertex(*Node), TEXT("The connection sets every variant vertex")));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FindVertexDataType(Builder, NodeID, DataTypeSupportFixtures::GetOutputName(),
			EVertexDirection::Output), TEXT("The shared variant output takes the same data type")));
	}
};

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
