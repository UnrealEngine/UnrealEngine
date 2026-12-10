// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendNodeUpdateTransform.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendTransform.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers whether a node update may leave a vertex with no data type. Node update transforms are editor-only.
#if WITH_EDITORONLY_DATA

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeUpdateUnsetVertex
{
	static const FName TypeVariantName = "Type";
	static const FVertexName DataInName = "Data In";
	static const FVertexName DataOutName = "Data Out";

	static const FNodeClassName& GetTestNodeClassName()
	{
		static const FNodeClassName ClassName{ "Test", "NodeUpdateUnsetVertex", "" };
		return ClassName;
	}

	static Frontend::FModuleInfo GetTestModuleInfo()
	{
		return Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") };
	}

	// A Data In input and a Data Out output sharing the Type variant. A new node leaves the variant unselected.
	template<int32 MajorVersion, int32 MinorVersion>
	class TOperator : public FNoOpOperator
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					GetTestNodeClassName(),
					MajorVersion,
					MinorVersion,
					INVTEXT("Node Update Unset Vertex Test"),
					INVTEXT("Test node for node updates that leave a vertex with no data type"),
					{}, // Author
					{}, // Prompt if missing
					CreateClassInterface(
						TInputVariantVertex<float, int32>(DataInName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Data input") }),
						TOutputVariantVertex<float, int32>(DataOutName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Data output") })
					),
					{}, // Category
					{}, // Keywords
					FNodeDisplayStyle()
				};
			};
			static const FNodeClassMetadata Info = Create();
			return Info;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			return MakeUnique<TOperator>();
		}
	};

	using FOperatorV1_0 = TOperator<1, 0>;
	using FOperatorV1_1 = TOperator<1, 1>;
	using FOperatorV2_0 = TOperator<2, 0>;

	template<typename OperatorType>
	static bool RegisterTestNode()
	{
		return Frontend::RegisterNode<TNodeFacade<OperatorType>, FMetaSoundDynamicInterfaceNodeConfiguration>(
			OperatorType::GetNodeInfo(), GetTestModuleInfo());
	}

	// Registered only while a test runs: the operator binds no vertex, so the automated node sweep would fail the node.
	static bool RegisterTestNodes()
	{
		const bool bV1_0 = RegisterTestNode<FOperatorV1_0>();
		const bool bV1_1 = RegisterTestNode<FOperatorV1_1>();
		const bool bV2_0 = RegisterTestNode<FOperatorV2_0>();
		return bV1_0 && bV1_1 && bV2_0;
	}

	static void UnregisterTestNodes()
	{
		Frontend::UnregisterNode(FOperatorV1_0::GetNodeInfo(), GetTestModuleInfo());
		Frontend::UnregisterNode(FOperatorV1_1::GetNodeInfo(), GetTestModuleInfo());
		Frontend::UnregisterNode(FOperatorV2_0::GetNodeInfo(), GetTestModuleInfo());
	}

	// Updates version 1 to version 2 with no variant selected, so every variant vertex is unset.
	class FUpdateTransform : public Frontend::FBaseNodeUpdateTransform
	{
	public:
		explicit FUpdateTransform(bool bInAllowsUnsetVertices)
			: FBaseNodeUpdateTransform(Frontend::FNodeClassRegistryKey(FOperatorV2_0::GetNodeInfo()))
			, bAllowsUnsetVertices(bInAllowsUnsetVertices)
		{
		}

		virtual bool ShouldAutoApply() const override
		{
			return true;
		}

		virtual bool AllowsUnsetVertices() const override
		{
			return bAllowsUnsetVertices;
		}

		virtual Frontend::FNodeUpdateTransformData CreateNodeUpdateTransformData(const FMetaSoundFrontendDocumentBuilder& InBuilder,
			const FGuid& InNodeID, const FGuid* InPageID) const override
		{
			Frontend::FNodeUpdateTransformData Data = FBaseNodeUpdateTransform::CreateNodeUpdateTransformData(InBuilder, InNodeID, InPageID);
			Data.NodeReplacementData.Configuration = Frontend::INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(GetNewNodeClassKey());
			return Data;
		}

	private:
		bool bAllowsUnsetVertices = true;
	};

	static void RegisterUpdateTransform(bool bInAllowsUnsetVertices)
	{
		Frontend::INodeClassRegistry::GetChecked().RegisterCustomNodeUpdateTransform(
			FMetasoundFrontendClassName(GetTestNodeClassName()), 1, MakeShared<const FUpdateTransform>(bInAllowsUnsetVertices));
	}

	static void UnregisterUpdateTransform()
	{
		Frontend::INodeClassRegistry::GetChecked().UnregisterCustomNodeUpdateTransform(FMetasoundFrontendClassName(GetTestNodeClassName()), 1);
	}

	static void AutoUpdate(FMetaSoundFrontendDocumentBuilder& InOutBuilder)
	{
		Frontend::FAutoUpdateRootGraph(FString(TEXT("NodeUpdateUnsetVertexTest")), true).Transform(InOutBuilder);
	}

	static const FMetasoundFrontendVersionNumber* FindNodeClassVersion(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		const FMetasoundFrontendClass* Class = Node ? InBuilder.FindDependency(Node->ClassID) : nullptr;
		return Class ? &Class->Metadata.GetVersion() : nullptr;
	}
}

TEST_CLASS_WITH_TAGS(
	MetasoundNodeUpdateUnsetVertexTests,
	"Audio.Metasound.Builder.NodeUpdateUnsetVertex",
	"[MustPass]")
{
	bool bNodesRegistered = false;

	BEFORE_EACH()
	{
		bNodesRegistered = Metasound::Test::NodeUpdateUnsetVertex::RegisterTestNodes();
	}

	// The transform is registered by the tests that use it, since auto-update applies it to every version 1 node.
	AFTER_EACH()
	{
		Metasound::Test::NodeUpdateUnsetVertex::UnregisterUpdateTransform();
		Metasound::Test::NodeUpdateUnsetVertex::UnregisterTestNodes();
	}

	FMetaSoundFrontendDocumentBuilder* CreateBuilder(FName InName)
	{
		EMetaSoundBuilderResult BuilderResult = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InName, BuilderResult);
		if (PatchBuilder == nullptr || BuilderResult != EMetaSoundBuilderResult::Succeeded)
		{
			return nullptr;
		}
		return &PatchBuilder->GetBuilder();
	}

	TEST_METHOD(RefusingTransformKeepsTheOldNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeUpdateUnsetVertex;

		ASSERT_THAT(IsTrue(bNodesRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		RegisterUpdateTransform(/*bInAllowsUnsetVertices=*/false);

		FMetaSoundFrontendDocumentBuilder* Builder = CreateBuilder("NodeUpdateRefusesUnsetVertex");
		ASSERT_THAT(IsNotNull(Builder));

		const FMetasoundFrontendNode* Node = Builder->AddNodeByClassName(FMetasoundFrontendClassName(GetTestNodeClassName()), 1);
		ASSERT_THAT(IsNotNull(Node));
		const FGuid NodeID = Node->GetID();
		const FGuid ClassID = Node->ClassID;
		const FMetasoundFrontendVertex* Input = Builder->FindNodeInput(NodeID, DataInName);
		const FMetasoundFrontendVertex* Output = Builder->FindNodeOutput(NodeID, DataOutName);
		ASSERT_THAT(IsNotNull(Input));
		ASSERT_THAT(IsNotNull(Output));
		const FGuid InputID = Input->VertexID;
		const FGuid OutputID = Output->VertexID;

		TestRunner->AddExpectedMessagePlain(TEXT("would have no data type"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		AutoUpdate(*Builder);

		const FMetasoundFrontendNode* UpdatedNode = Builder->FindNode(NodeID);
		ASSERT_THAT(IsNotNull(UpdatedNode));
		ASSERT_THAT(AreEqual(UpdatedNode->ClassID, ClassID));

		const FMetasoundFrontendVersionNumber* Version = FindNodeClassVersion(*Builder, NodeID);
		ASSERT_THAT(IsNotNull(Version));
		ASSERT_THAT(AreEqual(Version->Major, 1));

		const FMetasoundFrontendVertex* UpdatedInput = Builder->FindNodeInput(NodeID, DataInName);
		const FMetasoundFrontendVertex* UpdatedOutput = Builder->FindNodeOutput(NodeID, DataOutName);
		ASSERT_THAT(IsNotNull(UpdatedInput));
		ASSERT_THAT(IsNotNull(UpdatedOutput));
		ASSERT_THAT(AreEqual(UpdatedInput->VertexID, InputID));
		ASSERT_THAT(AreEqual(UpdatedOutput->VertexID, OutputID));
	}

	TEST_METHOD(AllowingTransformLeavesTheVertexUnset)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeUpdateUnsetVertex;

		ASSERT_THAT(IsTrue(bNodesRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		RegisterUpdateTransform(/*bInAllowsUnsetVertices=*/true);

		FMetaSoundFrontendDocumentBuilder* Builder = CreateBuilder("NodeUpdateAllowsUnsetVertex");
		ASSERT_THAT(IsNotNull(Builder));

		const FMetasoundFrontendNode* Node = Builder->AddNodeByClassName(FMetasoundFrontendClassName(GetTestNodeClassName()), 1);
		ASSERT_THAT(IsNotNull(Node));
		const FGuid NodeID = Node->GetID();

		AutoUpdate(*Builder);

		const FMetasoundFrontendVersionNumber* Version = FindNodeClassVersion(*Builder, NodeID);
		ASSERT_THAT(IsNotNull(Version));
		ASSERT_THAT(AreEqual(Version->Major, 2));

		const FMetasoundFrontendVertex* UpdatedInput = Builder->FindNodeInput(NodeID, DataInName);
		ASSERT_THAT(IsNotNull(UpdatedInput));
		ASSERT_THAT(IsTrue(UpdatedInput->IsUnset(), TEXT("Data In is unset after the update")));
	}

	// The plain minor version update allows unset vertices, so auto-update never fails because of one.
	TEST_METHOD(AutoUpdateKeepsAnUnsetVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeUpdateUnsetVertex;

		ASSERT_THAT(IsTrue(bNodesRegistered, TEXT("Test nodes registered in BEFORE_EACH")));

		FMetaSoundFrontendDocumentBuilder* Builder = CreateBuilder("AutoUpdateKeepsUnsetVertex");
		ASSERT_THAT(IsNotNull(Builder));

		// Version 1.1 registers after the node is added, so the node starts at 1.0 and auto-update takes the minor update.
		Frontend::UnregisterNode(FOperatorV1_1::GetNodeInfo(), GetTestModuleInfo());
		const FMetasoundFrontendNode* Node = Builder->AddNodeByClassName(FMetasoundFrontendClassName(GetTestNodeClassName()), 1);
		ASSERT_THAT(IsNotNull(Node));
		ASSERT_THAT(IsTrue(RegisterTestNode<FOperatorV1_1>(), TEXT("Version 1.1 registered after the node is added")));
		const FGuid NodeID = Node->GetID();
		const FMetasoundFrontendVertex* Input = Builder->FindNodeInput(NodeID, DataInName);
		ASSERT_THAT(IsNotNull(Input));
		ASSERT_THAT(IsTrue(Input->IsUnset(), TEXT("Data In starts unset")));

		AutoUpdate(*Builder);

		const FMetasoundFrontendVersionNumber* Version = FindNodeClassVersion(*Builder, NodeID);
		ASSERT_THAT(IsNotNull(Version));
		ASSERT_THAT(AreEqual(Version->Minor, 1));

		const FMetasoundFrontendVertex* UpdatedInput = Builder->FindNodeInput(NodeID, DataInName);
		ASSERT_THAT(IsNotNull(UpdatedInput));
		ASSERT_THAT(IsTrue(UpdatedInput->IsUnset(), TEXT("Data In stays unset after auto-update")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
