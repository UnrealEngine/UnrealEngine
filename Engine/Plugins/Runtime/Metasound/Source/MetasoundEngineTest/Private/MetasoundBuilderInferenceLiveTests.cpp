// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "UObject/Package.h"

// Covers data type inference through the UMetaSoundBuilderBase graph input and output connect functions while the builder auditions
// with live updates, and the frontend graph built after Builder API inference. The live callbacks send each document change to the
// dynamic operator transactor. The transactor logs an Error for a transaction on a node it does not hold, and any Error fails the test.
// The live graph is private to the source, so a test cannot check that it holds the inferred node and edge. The live builder skips an
// edge to a node the live graph omits, so the edge alone logs no error if the node never joined.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::BuilderInferenceLiveTests
{
	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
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

	// Owns a transient patch builder object. Releases its document from the builder registry when it goes out of scope.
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
} // namespace Metasound::Test::BuilderInferenceLiveTests

TEST_CLASS(MetasoundBuilderInferenceLiveTests, "Audio.Metasound.Builder.Inference.Live")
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

	bool AreFixturesRegistered() const
	{
		return TestNodes.IsValid() && TestNodes->IsRegistered();
	}

	TEST_METHOD(ConnectNodeOutputToGraphOutputInfersUnderLiveAudition)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceLiveTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedLiveAuditionSourceBuilder Source("BuilderInferenceLiveGraphOutput");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();
		ASSERT_THAT(IsTrue(Source.StartLiveAudition(), TEXT("Auditioning with live updates turns them on")));

		const FGuid FloatOutputID = AddGraphOutput(Builder, "FloatOut", GetFloatDataTypeName());
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue(FloatOutputID.IsValid() && UnsetID.IsValid(), TEXT("Every node is added during the audition")));
		const FMetasoundFrontendEdge Edge = MakeEdgeToGraphOutput(Builder, UnsetID, GetOutputName(), FloatOutputID);

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Source.GetObject().ConnectNodeOutputToGraphOutput("FloatOut", GetOutputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodeOutputToGraphOutput succeeds")));
		ASSERT_THAT(IsFalse(TestRunner->HasAnyErrors(), TEXT("The live update logs no error")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *FString::Join(Problems, TEXT("; ")))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The document holds the edge")));

		ASSERT_THAT(IsTrue(Builder.RemoveNode(UnsetID), TEXT("The inferred node is removed during the audition")));
	}

	TEST_METHOD(ConnectNodeInputToGraphInputInfersUnderLiveAudition)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceLiveTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedLiveAuditionSourceBuilder Source("BuilderInferenceLiveGraphInput");
		ASSERT_THAT(IsTrue(Source.IsValid(), TEXT("CreateSourceBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Source.Get();
		ASSERT_THAT(IsTrue(Source.StartLiveAudition(), TEXT("Auditioning with live updates turns them on")));

		FMetasoundFrontendLiteral DefaultValue;
		DefaultValue.Set(0.0f);
		EMetaSoundBuilderResult InputResult = EMetaSoundBuilderResult::Failed;
		const FMetaSoundBuilderNodeOutputHandle FloatInput = Source.GetObject().AddGraphInputNode("FloatIn", GetFloatDataTypeName(),
			DefaultValue, InputResult);
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue((InputResult == EMetaSoundBuilderResult::Succeeded) && UnsetID.IsValid(),
			TEXT("Every node is added during the audition")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInput.NodeID, UnsetID, GetInputName());

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Source.GetObject().ConnectNodeInputToGraphInput("FloatIn", GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodeInputToGraphInput succeeds")));
		ASSERT_THAT(IsFalse(TestRunner->HasAnyErrors(), TEXT("The live update logs no error")));
		const TArray<FString> Problems = FindFloatInferenceProblems(Builder, UnsetID);
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("float is inferred: %s"), *FString::Join(Problems, TEXT("; ")))));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The document holds the edge")));

		ASSERT_THAT(IsTrue(Builder.RemoveNode(UnsetID), TEXT("The inferred node is removed during the audition")));
	}

	// The graph build omits a node with an unset vertex. A node whose data type the Builder API inferred is no longer unset, so the
	// built graph keeps it and its edges.
	TEST_METHOD(GraphBuiltAfterBuilderInferenceKeepsTheInferredNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigInferenceFixtures;
		using namespace Metasound::Test::BuilderInferenceLiveTests;

		ASSERT_THAT(IsTrue(AreFixturesRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilderObject Patch("BuilderInferenceGraphBuild");
		ASSERT_THAT(IsTrue(Patch.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = Patch.Get();

		FMetasoundFrontendLiteral DefaultValue;
		DefaultValue.Set(0.0f);
		EMetaSoundBuilderResult InputResult = EMetaSoundBuilderResult::Failed;
		const FMetaSoundBuilderNodeOutputHandle FloatInput = Patch.GetObject().AddGraphInputNode("FloatIn", GetFloatDataTypeName(),
			DefaultValue, InputResult);
		const FGuid UnsetID = AddFixtureNode(Builder, ETestNode::UnsetVariant, NAME_None);
		ASSERT_THAT(IsTrue((InputResult == EMetaSoundBuilderResult::Succeeded) && UnsetID.IsValid(), TEXT("Every node is added")));
		const FMetasoundFrontendEdge Edge = MakeEdgeFromGraphInput(Builder, FloatInput.NodeID, UnsetID, GetInputName());

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Patch.GetObject().ConnectNodes(GetOutputHandle(Edge), GetInputHandle(Edge), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("ConnectNodes infers float")));
		ASSERT_THAT(IsNull(FindUnsetVertex(*Builder.FindNode(UnsetID)), TEXT("The node is no longer unset")));

		const FMetasoundFrontendDocument& Document = Builder.GetConstDocumentChecked();
		const TUniquePtr<FFrontendGraph> Graph = Frontend::FGraphBuilder::CreateGraph(Document,
			FTopLevelAssetPath(GetTransientPackage()->GetFName(), "BuilderInferenceGraphBuild"));
		ASSERT_THAT(IsTrue(Graph.IsValid(), TEXT("The graph builds")));
		ASSERT_THAT(IsNotNull(Graph->FindNode(UnsetID), TEXT("The built graph keeps the inferred node")));

		const FMetasoundFrontendGraph& DocumentGraph = Builder.FindConstBuildGraphChecked();
		ASSERT_THAT(AreEqual(DocumentGraph.Edges.Num(), Graph->GetDataEdges().Num(), TEXT("The built graph keeps every edge")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
