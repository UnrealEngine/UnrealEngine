// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers the apply step that SetNodeConfiguration and data type inference share, through SetNodeConfiguration and
// UpdateNodeInterfaceFromConfiguration.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigApplyTests
{
	static const FName ChannelsSubInterfaceName = "Channels";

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

	// A test node with a two-channel sub-interface by default. Narrowing it removes an input and an output.
	static FMetasoundFrontendClassName GetSubInterfaceNodeClassName()
	{
		return FMetasoundFrontendClassName{ "Test", "ConfigSubInterface", "" };
	}

	// Owns a transient patch builder, and releases its document from the builder registry when it goes out of scope.
	class FScopedPatchBuilder
	{
	public:
		explicit FScopedPatchBuilder(FName InBuilderName)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundPatchBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InBuilderName, Result);
			if (NewBuilder && (Result == EMetaSoundBuilderResult::Succeeded))
			{
				PatchBuilder = NewBuilder;
				ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
			}
		}

		~FScopedPatchBuilder()
		{
			if (PatchBuilder)
			{
				Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
			}
		}

		FScopedPatchBuilder(const FScopedPatchBuilder&) = delete;
		FScopedPatchBuilder& operator=(const FScopedPatchBuilder&) = delete;

		bool IsValid() const
		{
			return PatchBuilder != nullptr;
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

	static const FMetasoundFrontendVertex* FindVertex(const TArray<FMetasoundFrontendVertex>& InVertices, FName InName)
	{
		return InVertices.FindByPredicate([InName](const FMetasoundFrontendVertex& InVertex)
		{
			return InVertex.Name == InName;
		});
	}

	// The class interface InNode's configuration presents once the vertex takes InDataType. It is asked of a copy, as inference asks
	// it, so the node's own configuration stays as it is.
	static TInstancedStruct<FMetasoundFrontendClassInterface> FindInterfaceAfterSet(const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FGuid& InNodeID, FName InVertexName, EVertexDirection InDirection, FName InDataType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		const FMetasoundFrontendClass* Class = Node ? InBuilder.FindDependency(Node->ClassID) : nullptr;
		if (Class && Node->Configuration.IsValid())
		{
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
			return Configuration.GetMutable().TrySetVertexDataType(*Class, *Node, InVertexName, InDirection, InDataType)
				? Configuration.GetMutable().OverrideDefaultInterface(*Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		}
		return {};
	}

	// Sets a data type through the node's configuration and SetNodeConfiguration, so the configuration and the interface agree before
	// a test applies anything.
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

	// The vertices list the class vertices, in class order, with the class's data types.
	template<typename VertexType, typename ClassVertexType>
	static bool HasClassVertices(const TArray<VertexType>& InVertices, const TArray<ClassVertexType>& InClassVertices)
	{
		if (InVertices.Num() != InClassVertices.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InVertices.Num(); ++Index)
		{
			if ((InVertices[Index].Name != InClassVertices[Index].Name) || (InVertices[Index].TypeName != InClassVertices[Index].TypeName))
			{
				return false;
			}
		}
		return true;
	}

	static bool HasClassInterface(const FMetasoundFrontendNodeInterface& InNodeInterface, const FMetasoundFrontendClassInterface& InClassInterface)
	{
		return HasClassVertices(InNodeInterface.Inputs, InClassInterface.Inputs)
			&& HasClassVertices(InNodeInterface.Outputs, InClassInterface.Outputs);
	}

	// Every vertex of InBefore that InAfter still has, by name, kept its VertexID.
	static bool KeepsVertexIDs(const TArray<FMetasoundFrontendVertex>& InBefore, const TArray<FMetasoundFrontendVertex>& InAfter)
	{
		for (const FMetasoundFrontendVertex& Before : InBefore)
		{
			const FMetasoundFrontendVertex* After = FindVertex(InAfter, Before.Name);
			if (After && (After->VertexID != Before.VertexID))
			{
				return false;
			}
		}
		return true;
	}

	static bool KeepsVertexIDs(const FMetasoundFrontendNodeInterface& InBefore, const FMetasoundFrontendNodeInterface& InAfter)
	{
		return KeepsVertexIDs(InBefore.Inputs, InAfter.Inputs) && KeepsVertexIDs(InBefore.Outputs, InAfter.Outputs);
	}

	// The vertices of InBefore that InAfter no longer has, by name.
	static TArray<FMetasoundFrontendVertex> FindRemovedVertices(const TArray<FMetasoundFrontendVertex>& InBefore,
		const TArray<FMetasoundFrontendVertex>& InAfter)
	{
		TArray<FMetasoundFrontendVertex> Removed;
		for (const FMetasoundFrontendVertex& Before : InBefore)
		{
			if (!FindVertex(InAfter, Before.Name))
			{
				Removed.Add(Before);
			}
		}
		return Removed;
	}

	static FMetasoundFrontendLiteral MakeFloatLiteral(float InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		return Literal;
	}

	// Connects an output to an input by vertex name, and returns the edge, or an edge with no node IDs if the edge is invalid.
	static FMetasoundFrontendEdge Connect(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InToNodeID, FName InInputName)
	{
		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InFromNodeID, InOutputName);
		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InToNodeID, InInputName);
		if (!Output || !Input)
		{
			return FMetasoundFrontendEdge();
		}

		const FMetasoundFrontendEdge Edge{ InFromNodeID, Output->VertexID, InToNodeID, Input->VertexID };
		if (InBuilder.IsValidEdge(Edge) != Frontend::EInvalidEdgeReason::None)
		{
			return FMetasoundFrontendEdge();
		}

		FMetasoundFrontendEdge NewEdge = Edge;
		InBuilder.AddEdge(MoveTemp(NewEdge));
		return Edge;
	}

	// Counts OnNodeConfigurationUpdated broadcasts for the builder's build page while in scope.
	class FScopedConfigurationUpdateCounter
	{
	public:
		explicit FScopedConfigurationUpdateCounter(FMetaSoundFrontendDocumentBuilder& InBuilder)
			: Delegate(InBuilder.GetDocumentDelegates().FindGraphDelegatesChecked(InBuilder.GetBuildPageID())
				.NodeDelegates.OnNodeConfigurationUpdated)
		{
			Handle = Delegate.AddLambda([this](int32 InNodeIndex)
			{
				NodeIndices.Add(InNodeIndex);
			});
		}

		~FScopedConfigurationUpdateCounter()
		{
			Delegate.Remove(Handle);
		}

		FScopedConfigurationUpdateCounter(const FScopedConfigurationUpdateCounter&) = delete;
		FScopedConfigurationUpdateCounter& operator=(const FScopedConfigurationUpdateCounter&) = delete;

		TArray<int32> NodeIndices;

	private:
		FOnMetaSoundFrontendDocumentMutateArray& Delegate;
		FDelegateHandle Handle;
	};

	// Clears the document's record of modified nodes, so a test sees what one call records.
	static void ResetModifyContext(const FMetaSoundFrontendDocumentBuilder& InBuilder)
	{
#if WITH_EDITORONLY_DATA
		InBuilder.GetConstDocumentChecked().Metadata.ModifyContext.Reset();
#endif // WITH_EDITORONLY_DATA
	}

	// True if the document records InNodeID as modified. Without editor-only data there is no record, and nothing to check.
	static bool IsNodeModified(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
#if WITH_EDITORONLY_DATA
		return InBuilder.GetConstDocumentChecked().Metadata.ModifyContext.GetNodeIDsModified().Contains(InNodeID);
#else
		return true;
#endif // WITH_EDITORONLY_DATA
	}
} // namespace Metasound::Test::NodeConfigApplyTests

TEST_CLASS(MetasoundNodeConfigApplyTests, "Audio.Metasound.NodeConfig.Apply")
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

	// An unset node is typed, then retyped, through its configuration. Every vertex keeps its ID, and the interface the configuration
	// returns becomes the stored override.
	TEST_METHOD(AppliedInterfaceKeepsVertexIDsByName)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilder PatchBuilder("NodeConfigApplyKeepsVertexIDs");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::UnsetVariant), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The unset variant node is added")));
		const FGuid NodeID = Node->GetID();
		const FMetasoundFrontendNodeInterface Before = Node->Interface;
		const FMetasoundFrontendVertex* UnsetInput = FindVertex(Before.Inputs, GetInputName());
		ASSERT_THAT(IsTrue(UnsetInput && UnsetInput->TypeName.IsNone(), TEXT("The variant input starts unset")));

		for (const FName DataType : { GetFloatDataTypeName(), GetInt32DataTypeName() })
		{
			const FString Description = FString::Printf(TEXT("Applying the interface for %s"), *DataType.ToString());
			TInstancedStruct<FMetasoundFrontendClassInterface> Returned =
				FindInterfaceAfterSet(Builder, NodeID, GetInputName(), EVertexDirection::Input, DataType);
			ASSERT_THAT(IsTrue(Returned.IsValid(), FString::Printf(TEXT("%s: the configuration returns an interface"), *Description)));
			const FMetasoundFrontendClassInterface Expected = Returned.Get();

			ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, GetInputName(), EVertexDirection::Input, DataType), Description));
			Node = Builder.FindNode(NodeID);
			ASSERT_THAT(IsNotNull(Node, Description));

			ASSERT_THAT(IsTrue(HasClassInterface(Node->Interface, Expected),
				FString::Printf(TEXT("%s: the node follows the interface"), *Description)));
			ASSERT_THAT(IsTrue(KeepsVertexIDs(Before, Node->Interface), FString::Printf(TEXT("%s: every vertex keeps its ID"), *Description)));
			ASSERT_THAT(AreEqual(Before.Inputs.Num(), Node->Interface.Inputs.Num(), Description));
			ASSERT_THAT(AreEqual(Before.Outputs.Num(), Node->Interface.Outputs.Num(), Description));
			ASSERT_THAT(AreEqual(DataType, FindVertex(Node->Interface.Inputs, GetInputName())->TypeName, Description));
			ASSERT_THAT(AreEqual(DataType, FindVertex(Node->Interface.Outputs, GetOutputName())->TypeName, Description));

			const FMetasoundFrontendClassInterface* Override = Node->ClassInterfaceOverride.GetPtr();
			ASSERT_THAT(IsNotNull(Override, FString::Printf(TEXT("%s: the interface is stored as the override"), *Description)));
			ASSERT_THAT(IsTrue(HasClassInterface(Node->Interface, *Override), Description));
		}
	}

	TEST_METHOD(ApplyBroadcastsOnceAndRecordsTheModifiedNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilder PatchBuilder("NodeConfigApplyBroadcasts");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::UnsetVariant), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The unset variant node is added")));
		const FGuid NodeID = Node->GetID();
		const int32* NodeIndex = Builder.FindNodeIndex(NodeID);
		ASSERT_THAT(IsNotNull(NodeIndex));
		const int32 ExpectedNodeIndex = *NodeIndex;

		FScopedConfigurationUpdateCounter Counter(Builder);
		ResetModifyContext(Builder);
#if WITH_EDITORONLY_DATA
		ASSERT_THAT(IsFalse(IsNodeModified(Builder, NodeID), TEXT("The modify context starts clear")));
#endif // WITH_EDITORONLY_DATA

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, GetInputName(), EVertexDirection::Input, GetFloatDataTypeName())));
		ASSERT_THAT(AreEqual(1, Counter.NodeIndices.Num(), TEXT("OnNodeConfigurationUpdated fires once")));
		ASSERT_THAT(AreEqual(ExpectedNodeIndex, Counter.NodeIndices[0], TEXT("OnNodeConfigurationUpdated names the node")));
		ASSERT_THAT(IsTrue(IsNodeModified(Builder, NodeID), TEXT("The node is in the modify context")));

		Counter.NodeIndices.Reset();
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Builder.FindNode(NodeID)->Configuration;
		ASSERT_THAT(IsFalse(Builder.SetNodeConfiguration(FGuid::NewGuid(), MoveTemp(Configuration)), TEXT("An unknown node is refused")));
		ASSERT_THAT(IsTrue(Counter.NodeIndices.IsEmpty(), TEXT("A refused update broadcasts nothing")));
	}

	// The VertexID survives a retype, so a node-level literal would carry over. It does only while the new data type prefers the
	// literal's literal type: float and FTime both prefer a float literal, and int32 prefers an integer literal.
	TEST_METHOD(RetypeDropsALiteralOnlyWhenThePreferredLiteralTypeChanges)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		const Frontend::IDataTypeRegistry& DataTypeRegistry = Frontend::IDataTypeRegistry::Get();
		ASSERT_THAT(AreEqual(ELiteralType::Float, DataTypeRegistry.GetDesiredLiteralType(GetFloatDataTypeName())));
		ASSERT_THAT(AreEqual(ELiteralType::Float, DataTypeRegistry.GetDesiredLiteralType(GetTimeDataTypeName())));
		ASSERT_THAT(AreEqual(ELiteralType::Integer, DataTypeRegistry.GetDesiredLiteralType(GetInt32DataTypeName())));

		FScopedPatchBuilder PatchBuilder("NodeConfigApplyLiteralDrop");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::AnyVertex), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The Any vertex node is added")));
		const FGuid NodeID = Node->GetID();
		const FName InputName = GetInputName();

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, InputName, EVertexDirection::Input, GetFloatDataTypeName())));
		const FMetasoundFrontendVertex* InputVertex = Builder.FindNodeInput(NodeID, GetInputName());
		ASSERT_THAT(IsNotNull(InputVertex));
		const FGuid InputID = InputVertex->VertexID;
		const FMetasoundFrontendLiteral Literal = MakeFloatLiteral(0.5f);
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, InputID, Literal), TEXT("A float literal is set on the float input")));

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, InputName, EVertexDirection::Input, GetTimeDataTypeName())));
		const FMetasoundFrontendVertexLiteral* KeptLiteral = Builder.FindNodeInputDefault(NodeID, InputID);
		ASSERT_THAT(IsNotNull(KeptLiteral, TEXT("A retype to FTime keeps the float literal")));
		ASSERT_THAT(IsTrue(KeptLiteral->Value == Literal, TEXT("The kept literal keeps its value")));

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, NodeID, InputName, EVertexDirection::Input, GetInt32DataTypeName())));
		ASSERT_THAT(IsNull(Builder.FindNodeInputDefault(NodeID, InputID), TEXT("A retype to int32 drops the float literal")));
		InputVertex = Builder.FindNodeInput(NodeID, GetInputName());
		ASSERT_THAT(IsNotNull(InputVertex, TEXT("The retyped input remains")));
		ASSERT_THAT(IsTrue(InputVertex->VertexID == InputID, TEXT("The retyped input keeps its ID")));
		ASSERT_THAT(AreEqual(GetInt32DataTypeName(), InputVertex->TypeName));
	}

	// Update leaves the literals of removed inputs in Node.InputLiterals, so the apply step drops them itself. Literals on kept
	// inputs stay.
	TEST_METHOD(RemovedInputsLoseTheirLiterals)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigApplyTests;

		FScopedPatchBuilder PatchBuilder("NodeConfigApplyRemovedLiterals");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetSubInterfaceNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The sub-interface test node is registered and added")));
		ASSERT_THAT(IsNotNull(Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>(),
			TEXT("The sub-interface test node carries a dynamic interface configuration")));
		const FGuid NodeID = Node->GetID();
		const FMetasoundFrontendNodeInterface Before = Node->Interface;

		for (int32 InputIndex = 0; InputIndex < Before.Inputs.Num(); ++InputIndex)
		{
			const FMetasoundFrontendLiteral Literal = MakeFloatLiteral(static_cast<float>(InputIndex) + 0.5f);
			ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, Before.Inputs[InputIndex].VertexID, Literal),
				Before.Inputs[InputIndex].Name.ToString()));
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Narrowed = Node->Configuration;
		Narrowed.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>().SubInterfaceCounts.Add(ChannelsSubInterfaceName, 1);

		ASSERT_THAT(IsTrue(Builder.SetNodeConfiguration(NodeID, MoveTemp(Narrowed))));
		Node = Builder.FindNode(NodeID);
		ASSERT_THAT(IsNotNull(Node));

		const TArray<FMetasoundFrontendVertex> RemovedInputs = FindRemovedVertices(Before.Inputs, Node->Interface.Inputs);
		ASSERT_THAT(AreEqual(1, RemovedInputs.Num(), TEXT("Narrowing to one channel removes the second channel's input")));
		for (const FMetasoundFrontendVertexLiteral& VertexLiteral : Node->InputLiterals)
		{
			ASSERT_THAT(IsTrue(VertexLiteral.VertexID != RemovedInputs[0].VertexID, TEXT("No literal is left for the removed input")));
		}

		ASSERT_THAT(AreEqual(Node->Interface.Inputs.Num(), Node->InputLiterals.Num(), TEXT("Only the kept inputs' literals remain")));
		for (int32 InputIndex = 0; InputIndex < Before.Inputs.Num(); ++InputIndex)
		{
			const FMetasoundFrontendVertex& BeforeInput = Before.Inputs[InputIndex];
			if (BeforeInput.VertexID == RemovedInputs[0].VertexID)
			{
				continue;
			}

			const FMetasoundFrontendVertexLiteral* KeptLiteral = Builder.FindNodeInputDefault(NodeID, BeforeInput.VertexID);
			ASSERT_THAT(IsNotNull(KeptLiteral, FString::Printf(TEXT("%s keeps its literal"), *BeforeInput.Name.ToString())));
			ASSERT_THAT(IsTrue(KeptLiteral->Value == MakeFloatLiteral(static_cast<float>(InputIndex) + 0.5f), BeforeInput.Name.ToString()));
		}
	}

	// U -> M -> D, where U holds a concrete enum and M and D hold the enum base. Retyping M to the concrete enum keeps both of its
	// edges valid, so the apply step removes neither.
	TEST_METHOD(EdgesThatStayValidSurviveADataTypeOnlyChange)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsTrue(IsCastable(GetTestEnumDataTypeName(), GetEnumBaseDataTypeName()), TEXT("The test enum casts to the enum base")));
		FScopedPatchBuilder PatchBuilder("NodeConfigApplyKeptEdges");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FName InputName = GetInputName();
		TArray<FGuid> NodeIDs;
		for (const FName DataType : { GetTestEnumDataTypeName(), GetEnumBaseDataTypeName(), GetEnumBaseDataTypeName() })
		{
			const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::EnumBaseVariant), 1);
			ASSERT_THAT(IsNotNull(Node, TEXT("The enum base variant node is added")));
			ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, Node->GetID(), InputName, EVertexDirection::Input, DataType),
				DataType.ToString()));
			NodeIDs.Add(Node->GetID());
		}
		const FGuid& UpstreamID = NodeIDs[0];
		const FGuid& MiddleID = NodeIDs[1];
		const FGuid& DownstreamID = NodeIDs[2];

		const FMetasoundFrontendEdge InEdge = Connect(Builder, UpstreamID, GetOutputName(), MiddleID, GetInputName());
		const FMetasoundFrontendEdge OutEdge = Connect(Builder, MiddleID, GetOutputName(), DownstreamID, GetInputName());
		ASSERT_THAT(IsTrue(InEdge.FromNodeID.IsValid() && OutEdge.FromNodeID.IsValid(), TEXT("Both edges are valid and added")));
		const int32 NumEdges = Builder.FindConstBuildGraphChecked().Edges.Num();

		ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, MiddleID, InputName, EVertexDirection::Input, GetTestEnumDataTypeName())));
		ASSERT_THAT(AreEqual(GetTestEnumDataTypeName(), Builder.FindNodeInput(MiddleID, GetInputName())->TypeName, TEXT("The input is retyped")));
		ASSERT_THAT(AreEqual(GetTestEnumDataTypeName(), Builder.FindNodeOutput(MiddleID, GetOutputName())->TypeName, TEXT("The output is retyped")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(InEdge), TEXT("The edge into the retyped input survives")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(OutEdge), TEXT("The edge from the retyped output survives")));
		ASSERT_THAT(AreEqual(NumEdges, Builder.FindConstBuildGraphChecked().Edges.Num(), TEXT("The apply step removes no edge")));
	}

	// UpdateNodeInterfaceFromConfiguration on an External node stores the configuration's OverrideDefaultInterface as the override.
	// The node interface follows it in class order with every kept vertex's ID. An edge with data types that no longer cast is removed,
	// and a literal the new data type still prefers stays. The update broadcasts once and records the node.
	TEST_METHOD(UpdateFromConfigurationRetypesAsBefore)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		ASSERT_THAT(IsFalse(IsCastable(GetFloatDataTypeName(), GetTimeDataTypeName()), TEXT("float does not cast to FTime")));
		ASSERT_THAT(IsFalse(IsCastable(GetTimeDataTypeName(), GetFloatDataTypeName()), TEXT("FTime does not cast to float")));
		FScopedPatchBuilder PatchBuilder("NodeConfigApplyUpdateRetypes");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FName InputName = GetInputName();
		TArray<FGuid> NodeIDs;
		for (int32 NodeIndex = 0; NodeIndex < 3; ++NodeIndex)
		{
			const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(ETestNode::FloatTimeVariant), 1);
			ASSERT_THAT(IsNotNull(Node, TEXT("The float and FTime variant node is added")));
			ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, Node->GetID(), InputName, EVertexDirection::Input, GetFloatDataTypeName())));
			NodeIDs.Add(Node->GetID());
		}
		const FGuid& MiddleID = NodeIDs[1];

		const FMetasoundFrontendEdge InEdge = Connect(Builder, NodeIDs[0], GetOutputName(), MiddleID, GetInputName());
		const FMetasoundFrontendEdge OutEdge = Connect(Builder, MiddleID, GetOutputName(), NodeIDs[2], GetInputName());
		ASSERT_THAT(IsTrue(InEdge.FromNodeID.IsValid() && OutEdge.FromNodeID.IsValid(), TEXT("Both edges are valid and added")));

		const FMetasoundFrontendNode* Middle = Builder.FindNode(MiddleID);
		const FGuid MiddleInputID = Builder.FindNodeInput(MiddleID, GetInputName())->VertexID;
		const FMetasoundFrontendLiteral Literal = MakeFloatLiteral(0.25f);
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(MiddleID, MiddleInputID, Literal)));
		const FMetasoundFrontendNodeInterface Before = Middle->Interface;

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Middle->Configuration;
		FMetaSoundDynamicInterfaceNodeConfiguration* Dynamic = Configuration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsNotNull(Dynamic, TEXT("The variant node carries a dynamic interface configuration")));
		Dynamic->VariantSelections.Add("Type", GetTimeDataTypeName());
		const FMetasoundFrontendClass* Class = Builder.FindDependency(Middle->ClassID);
		ASSERT_THAT(IsNotNull(Class));
		const TInstancedStruct<FMetasoundFrontendClassInterface> ExpectedOverride = Configuration.Get().OverrideDefaultInterface(*Class);
		ASSERT_THAT(IsTrue(ExpectedOverride.IsValid()));

		FScopedConfigurationUpdateCounter Counter(Builder);
		ResetModifyContext(Builder);
		ASSERT_THAT(IsTrue(Builder.SetNodeConfiguration(MiddleID, MoveTemp(Configuration)), TEXT("SetNodeConfiguration updates the interface")));

		Middle = Builder.FindNode(MiddleID);
		const FMetasoundFrontendClassInterface* StoredOverride = Middle->ClassInterfaceOverride.GetPtr();
		ASSERT_THAT(IsNotNull(StoredOverride, TEXT("The configuration's interface is stored as the override")));
		ASSERT_THAT(IsTrue(HasClassVertices(StoredOverride->Inputs, ExpectedOverride.Get().Inputs)
			&& HasClassVertices(StoredOverride->Outputs, ExpectedOverride.Get().Outputs), TEXT("The stored override is OverrideDefaultInterface's")));
		ASSERT_THAT(IsTrue(HasClassInterface(Middle->Interface, ExpectedOverride.Get()), TEXT("The node follows the override in class order")));
		ASSERT_THAT(IsTrue(KeepsVertexIDs(Before, Middle->Interface), TEXT("Every vertex keeps its ID")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(InEdge), TEXT("The float edge into the FTime input is removed")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(OutEdge), TEXT("The edge from the FTime output into a float input is removed")));
		const FMetasoundFrontendVertexLiteral* KeptLiteral = Builder.FindNodeInputDefault(MiddleID, MiddleInputID);
		ASSERT_THAT(IsTrue(KeptLiteral && (KeptLiteral->Value == Literal), TEXT("The float literal stays, as FTime prefers a float literal")));
		ASSERT_THAT(AreEqual(1, Counter.NodeIndices.Num(), TEXT("OnNodeConfigurationUpdated fires once")));
		ASSERT_THAT(IsTrue(IsNodeModified(Builder, MiddleID), TEXT("The node is in the modify context")));

		// A second update finds nothing to change, and still broadcasts and reports the node found.
		const FMetasoundFrontendNodeInterface Updated = Middle->Interface;
		ASSERT_THAT(IsTrue(Builder.UpdateNodeInterfaceFromConfiguration(MiddleID)));
		Middle = Builder.FindNode(MiddleID);
		ASSERT_THAT(IsTrue(HasClassInterface(Middle->Interface, ExpectedOverride.Get()) && KeepsVertexIDs(Updated, Middle->Interface)));
		ASSERT_THAT(AreEqual(2, Counter.NodeIndices.Num(), TEXT("Each update broadcasts")));
		ASSERT_THAT(IsFalse(Builder.UpdateNodeInterfaceFromConfiguration(FGuid::NewGuid()), TEXT("An unknown node is not found")));
	}

	// Narrowing a sub-interface through the configuration removes the second channel's vertices: an edge on the removed output goes,
	// an edge on the kept output stays, the kept vertices keep their IDs, and the removed input's literal goes with its vertex.
	TEST_METHOD(UpdateFromConfigurationNarrowsAsBefore)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigApplyTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		FScopedPatchBuilder PatchBuilder("NodeConfigApplyUpdateNarrows");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetSubInterfaceNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The sub-interface test node is registered and added")));
		const FGuid NodeID = Node->GetID();
		const FMetasoundFrontendClass* Class = Builder.FindDependency(Node->ClassID);
		ASSERT_THAT(IsNotNull(Class));

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Narrowed = Node->Configuration;
		FMetaSoundDynamicInterfaceNodeConfiguration* Dynamic = Narrowed.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsNotNull(Dynamic, TEXT("The sub-interface test node carries a dynamic interface configuration")));
		Dynamic->SubInterfaceCounts.Add(ChannelsSubInterfaceName, 1);
		const TInstancedStruct<FMetasoundFrontendClassInterface> ExpectedOverride = Narrowed.Get().OverrideDefaultInterface(*Class);
		ASSERT_THAT(IsTrue(ExpectedOverride.IsValid()));

		// Which vertices go is read from the narrowed interface rather than from the expanded vertex names.
		const FMetasoundFrontendNodeInterface Before = Node->Interface;
		const FMetasoundFrontendNodeInterface NarrowedNodeInterface(ExpectedOverride.Get());
		const TArray<FMetasoundFrontendVertex> RemovedInputs = FindRemovedVertices(Before.Inputs, NarrowedNodeInterface.Inputs);
		const TArray<FMetasoundFrontendVertex> RemovedOutputs = FindRemovedVertices(Before.Outputs, NarrowedNodeInterface.Outputs);
		ASSERT_THAT(AreEqual(1, RemovedInputs.Num(), TEXT("Narrowing removes one input")));
		ASSERT_THAT(AreEqual(1, RemovedOutputs.Num(), TEXT("Narrowing removes one output")));
		const FMetasoundFrontendVertex* KeptOutput = Before.Outputs.FindByPredicate([&RemovedOutputs](const FMetasoundFrontendVertex& InOutput)
		{
			return InOutput.Name != RemovedOutputs[0].Name;
		});
		ASSERT_THAT(IsNotNull(KeptOutput));

		const FName InputName = GetInputName();
		TArray<FGuid> DownstreamIDs;
		for (int32 DownstreamIndex = 0; DownstreamIndex < 2; ++DownstreamIndex)
		{
			const FMetasoundFrontendNode* Downstream = Builder.AddNodeByClassName(GetClassName(ETestNode::FloatTimeVariant), 1);
			ASSERT_THAT(IsNotNull(Downstream));
			ASSERT_THAT(IsTrue(SetDataTypeThroughConfiguration(Builder, Downstream->GetID(), InputName, EVertexDirection::Input, GetFloatDataTypeName())));
			DownstreamIDs.Add(Downstream->GetID());
		}
		const FMetasoundFrontendEdge RemovedOutputEdge = Connect(Builder, NodeID, RemovedOutputs[0].Name, DownstreamIDs[0], GetInputName());
		const FMetasoundFrontendEdge KeptOutputEdge = Connect(Builder, NodeID, KeptOutput->Name, DownstreamIDs[1], GetInputName());
		ASSERT_THAT(IsTrue(RemovedOutputEdge.FromNodeID.IsValid() && KeptOutputEdge.FromNodeID.IsValid(), TEXT("Both edges are valid and added")));
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, RemovedInputs[0].VertexID, MakeFloatLiteral(0.75f))));

		FScopedConfigurationUpdateCounter Counter(Builder);
		ASSERT_THAT(IsTrue(Builder.SetNodeConfiguration(NodeID, MoveTemp(Narrowed)), TEXT("SetNodeConfiguration updates the interface")));

		Node = Builder.FindNode(NodeID);
		const FMetasoundFrontendClassInterface* StoredOverride = Node->ClassInterfaceOverride.GetPtr();
		ASSERT_THAT(IsNotNull(StoredOverride, TEXT("The configuration's interface is stored as the override")));
		ASSERT_THAT(IsTrue(HasClassVertices(StoredOverride->Inputs, ExpectedOverride.Get().Inputs)
			&& HasClassVertices(StoredOverride->Outputs, ExpectedOverride.Get().Outputs), TEXT("The stored override is OverrideDefaultInterface's")));
		ASSERT_THAT(IsTrue(HasClassInterface(Node->Interface, ExpectedOverride.Get()), TEXT("The node follows the override in class order")));
		ASSERT_THAT(IsTrue(KeepsVertexIDs(Before, Node->Interface), TEXT("Every kept vertex keeps its ID")));
		ASSERT_THAT(IsFalse(Builder.ContainsEdge(RemovedOutputEdge), TEXT("The edge on the removed output is removed")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(KeptOutputEdge), TEXT("The edge on the kept output stays")));
		ASSERT_THAT(IsNull(Builder.FindNodeInputDefault(NodeID, RemovedInputs[0].VertexID), TEXT("The removed input leaves no literal")));
		ASSERT_THAT(AreEqual(1, Counter.NodeIndices.Num(), TEXT("OnNodeConfigurationUpdated fires once")));
	}

	// A node without a configuration presents its class's default interface, so the update stores no override and leaves an interface
	// that already matches the default alone.
	TEST_METHOD(UpdateWithoutConfigurationKeepsTheDefaultInterface)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigApplyTests;

		FScopedPatchBuilder PatchBuilder("NodeConfigApplyUpdateDefault");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(FMetasoundFrontendClassName{ "UE", "Sine", "Audio" }, 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The sine node is added")));
		ASSERT_THAT(IsFalse(Node->Configuration.IsValid(), TEXT("The sine node has no configuration")));
		const FGuid NodeID = Node->GetID();
		const FMetasoundFrontendClass* Class = Builder.FindDependency(Node->ClassID);
		ASSERT_THAT(IsNotNull(Class));
		const FMetasoundFrontendNodeInterface Before = Node->Interface;

		ASSERT_THAT(IsFalse(Node->ClassInterfaceOverride.IsValid(), TEXT("The node starts with no override")));

		FScopedConfigurationUpdateCounter Counter(Builder);
		ResetModifyContext(Builder);
		ASSERT_THAT(IsTrue(Builder.UpdateNodeInterfaceFromConfiguration(NodeID)));
		Node = Builder.FindNode(NodeID);
		ASSERT_THAT(IsFalse(Node->ClassInterfaceOverride.IsValid(), TEXT("The update stores no override")));
		ASSERT_THAT(IsTrue(HasClassInterface(Node->Interface, Class->GetDefaultInterface()), TEXT("The node presents the default interface")));
		ASSERT_THAT(IsTrue(KeepsVertexIDs(Before, Node->Interface), TEXT("Every vertex keeps its ID")));
		ASSERT_THAT(AreEqual(1, Counter.NodeIndices.Num(), TEXT("OnNodeConfigurationUpdated fires once")));
#if WITH_EDITORONLY_DATA
		ASSERT_THAT(IsFalse(IsNodeModified(Builder, NodeID), TEXT("An unchanged interface records no modification")));
#endif // WITH_EDITORONLY_DATA
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
