// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeConfigInferenceTestFixtures.h"

#include "Algo/Sort.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "MetasoundAssetBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundSource.h"

namespace Metasound::Test::NodeConfigInferenceFixtures
{
	namespace FixturesPrivate
	{
		static FDataVertexMetadata MakeMetadata(const FText& InDescription)
		{
			return FDataVertexMetadata{ InDescription };
		}

		// The class declares In and Out unset, and the configuration sets their data type.
		static FVertexInterface CreateProbeVertexInterface(const FMetaSoundInferenceProbeTestNodeConfiguration& InConfiguration)
		{
			const bool bIsTyped = !InConfiguration.DataType.IsNone();
			const EVertexAccessType InputAccessType = (bIsTyped && InConfiguration.bTypedInputIsValue)
				? EVertexAccessType::Value
				: EVertexAccessType::Reference;

			FInputVertexInterface InputInterface;
			InputInterface.Add(FInputDataVertex(GetProbeInputName(), InConfiguration.DataType, MakeMetadata(INVTEXT("Probe input")),
				InputAccessType));

			FOutputVertexInterface OutputInterface;
			OutputInterface.Add(FOutputDataVertex(GetProbeOutputName(), InConfiguration.DataType, MakeMetadata(INVTEXT("Probe output")),
				EVertexAccessType::Reference));
			if (!bIsTyped || !InConfiguration.bRemoveExtraOutputWhenTyped)
			{
				const FName ExtraDataType = (bIsTyped && InConfiguration.bExtraOutputFollowsDataType)
					? InConfiguration.DataType
					: GetMetasoundDataTypeName<float>();
				OutputInterface.Add(FOutputDataVertex(GetProbeExtraOutputName(), ExtraDataType, MakeMetadata(INVTEXT("Probe extra output")),
					EVertexAccessType::Reference));
			}

			if (bIsTyped && InConfiguration.bAddOutputWhenTyped)
			{
				OutputInterface.Add(FOutputDataVertex(GetProbeAddedOutputName(), GetMetasoundDataTypeName<float>(),
					MakeMetadata(INVTEXT("Probe added output")), EVertexAccessType::Reference));
			}

			return FVertexInterface(MoveTemp(InputInterface), MoveTemp(OutputInterface));
		}

		class FProbeOperator : public FNoOpOperator
		{
		public:
			static const FNodeClassMetadata& GetNodeInfo()
			{
				auto Create = []() -> FNodeClassMetadata
				{
					return FNodeClassMetadata
					{
						FNodeClassName{ GetProbeClassName().Namespace, GetProbeClassName().Name, "" },
						1, // Major Version
						0, // Minor Version
						INVTEXT("Data Type Inference Probe"),
						INVTEXT("Test node for builder data type inference"),
						{}, // Author
						{}, // Prompt if missing
						FClassInterface(CreateProbeVertexInterface(FMetaSoundInferenceProbeTestNodeConfiguration())),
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
				return MakeUnique<FProbeOperator>();
			}
		};

		static Frontend::FModuleInfo GetModuleInfo()
		{
#if WITH_EDITORONLY_DATA
			return Frontend::FModuleInfo{ TEXT(UE_STRINGIZE(METASOUND_PLUGIN)), TEXT(UE_STRINGIZE(METASOUND_MODULE)) };
#else
			return Frontend::FModuleInfo{};
#endif
		}

		static bool HaveSameVertices(const TArray<FMetasoundFrontendVertex>& InLHS, const TArray<FMetasoundFrontendVertex>& InRHS)
		{
			if (InLHS.Num() != InRHS.Num())
			{
				return false;
			}

			for (int32 Index = 0; Index < InLHS.Num(); ++Index)
			{
				const FMetasoundFrontendVertex& LHS = InLHS[Index];
				const FMetasoundFrontendVertex& RHS = InRHS[Index];
				if ((LHS.Name != RHS.Name) || (LHS.TypeName != RHS.TypeName) || (LHS.VertexID != RHS.VertexID))
				{
					return false;
				}
			}
			return true;
		}

		static FString DescribeVertices(const TArray<FMetasoundFrontendVertex>& InVertices)
		{
			TArray<FString> Descriptions;
			for (const FMetasoundFrontendVertex& Vertex : InVertices)
			{
				Descriptions.Add(FString::Printf(TEXT("%s:%s:%s"), *Vertex.Name.ToString(), *Vertex.TypeName.ToString(),
					*Vertex.VertexID.ToString()));
			}
			return FString::Printf(TEXT("[%s]"), *FString::Join(Descriptions, TEXT(", ")));
		}

		static const FMetasoundFrontendClassVertex* FindClassVertex(const FMetasoundFrontendClassInterface& InInterface, FName InVertexName,
			EVertexDirection InDirection)
		{
			auto HasName = [InVertexName](const FMetasoundFrontendClassVertex& InVertex)
			{
				return InVertex.Name == InVertexName;
			};

			if (InDirection == EVertexDirection::Input)
			{
				return InInterface.Inputs.FindByPredicate(HasName);
			}
			return InInterface.Outputs.FindByPredicate(HasName);
		}
	} // namespace FixturesPrivate

	FMetasoundFrontendClassName GetProbeClassName()
	{
		return FMetasoundFrontendClassName{ "Test", "DataTypeInferenceProbe", "" };
	}

	FVertexName GetProbeInputName()
	{
		return "In";
	}

	FVertexName GetProbeOutputName()
	{
		return "Out";
	}

	FVertexName GetProbeExtraOutputName()
	{
		return "Extra";
	}

	FVertexName GetProbeAddedOutputName()
	{
		return "Added";
	}

	TArray<FName> GetProbeDataTypes()
	{
		return { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<int32>() };
	}

	FProbeState& GetProbeState()
	{
		static FProbeState State;
		return State;
	}

	void ResetProbeState()
	{
		GetProbeState() = FProbeState();
	}

	FScopedInferenceProbeNode::FScopedInferenceProbeNode()
	{
		using namespace FixturesPrivate;

		ResetProbeState();
		bIsRegistered = Frontend::RegisterNode<TNodeFacade<FProbeOperator>, FMetaSoundInferenceProbeTestNodeConfiguration>(
			FProbeOperator::GetNodeInfo(), GetModuleInfo());
	}

	FScopedInferenceProbeNode::~FScopedInferenceProbeNode()
	{
		using namespace FixturesPrivate;

		Frontend::UnregisterNode(FProbeOperator::GetNodeInfo(), GetModuleInfo());
		ResetProbeState();
	}

	bool FScopedInferenceProbeNode::IsRegistered() const
	{
		return bIsRegistered;
	}

	FScopedInferencePatchBuilder::FScopedInferencePatchBuilder(FName InBuilderName)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InBuilderName, Result);
		if (NewBuilder && (Result == EMetaSoundBuilderResult::Succeeded))
		{
			PatchBuilder = NewBuilder;
			ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		}
	}

	FScopedInferencePatchBuilder::~FScopedInferencePatchBuilder()
	{
		if (PatchBuilder)
		{
			Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
		}
	}

	bool FScopedInferencePatchBuilder::IsValid() const
	{
		return PatchBuilder != nullptr;
	}

	FMetaSoundFrontendDocumentBuilder& FScopedInferencePatchBuilder::Get() const
	{
		check(PatchBuilder);
		return PatchBuilder->GetBuilder();
	}

	FScopedLiveAuditionSourceBuilder::FScopedLiveAuditionSourceBuilder(FName InBuilderName)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;
		UMetaSoundSourceBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(InBuilderName, OnPlay, OnFinished,
			AudioOuts, Result, EMetaSoundOutputAudioFormat::Mono, true);
		if (NewBuilder && (Result == EMetaSoundBuilderResult::Succeeded))
		{
			SourceBuilder = NewBuilder;
			ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		}
	}

	FScopedLiveAuditionSourceBuilder::~FScopedLiveAuditionSourceBuilder()
	{
		if (AudioComponent)
		{
			AudioComponent->Stop();
			AudioComponent->RemoveFromRoot();
		}

		if (SourceBuilder)
		{
			// Auditioning registered the graph.
			UMetaSoundSource& Source = SourceBuilder->GetConstBuilder().CastDocumentObjectChecked<UMetaSoundSource>();
			static_cast<FMetasoundAssetBase&>(Source).UnregisterGraphWithFrontend();
			Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
		}
	}

	bool FScopedLiveAuditionSourceBuilder::IsValid() const
	{
		return SourceBuilder != nullptr;
	}

	UMetaSoundBuilderBase& FScopedLiveAuditionSourceBuilder::GetObject() const
	{
		check(SourceBuilder);
		return *SourceBuilder;
	}

	FMetaSoundFrontendDocumentBuilder& FScopedLiveAuditionSourceBuilder::Get() const
	{
		check(SourceBuilder);
		return SourceBuilder->GetBuilder();
	}

	bool FScopedLiveAuditionSourceBuilder::StartLiveAudition()
	{
		FAudioDevice* AudioDevice = GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
		if (!SourceBuilder || !AudioDevice)
		{
			return false;
		}

		if (!AudioComponent)
		{
			AudioComponent = NewObject<UAudioComponent>();
			AudioComponent->bAutoActivate = false;
			AudioComponent->bIsUISound = true;
			AudioComponent->AudioDeviceID = AudioDevice->DeviceID;
			AudioComponent->bAllowSpatialization = false;
			AudioComponent->AddToRoot();
		}

		constexpr bool bLiveUpdatesEnabled = true;
		SourceBuilder->Audition(nullptr, AudioComponent, FOnCreateAuditionGeneratorHandleDelegate(), bLiveUpdatesEnabled);
		return SourceBuilder->GetLiveUpdatesEnabled();
	}

	FMetasoundFrontendClassName GetCatMakeClassName()
	{
		return FMetasoundFrontendClassName{ "Experimental", "CatMakeOperator", "" };
	}

	FMetasoundFrontendClassName GetCatBreakClassName()
	{
		return FMetasoundFrontendClassName{ "Experimental", "CatBreakOperator", "" };
	}

	FName GetCatMonoFormat()
	{
		return "Cat:Mono1Dot0";
	}

	FName GetCatStereoFormat()
	{
		return "Cat:Stereo2Dot0";
	}

	FName GetCatMakeFormatVertexName()
	{
		return "Output";
	}

	FName GetCatBreakFormatVertexName()
	{
		return "Input";
	}

	FGuid AddFixtureNode(FMetaSoundFrontendDocumentBuilder& InBuilder, NodeConfigDataTypeApiFixtures::ETestNode InNode, FName InDataType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.AddNodeByClassName(NodeConfigDataTypeApiFixtures::GetClassName(InNode), 1);
		if (!Node)
		{
			return FGuid();
		}

		const FGuid NodeID = Node->GetID();
		const FName InputName = NodeConfigDataTypeApiFixtures::GetInputName();
		if (!InDataType.IsNone() && !SetDataTypeThroughConfiguration(InBuilder, NodeID, InputName, EVertexDirection::Input, InDataType))
		{
			return FGuid();
		}
		return NodeID;
	}

	FGuid AddProbeNode(FMetaSoundFrontendDocumentBuilder& InBuilder)
	{
		return AddNodeOfClass(InBuilder, GetProbeClassName());
	}

	FGuid AddNodeOfClass(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendClassName& InClassName)
	{
		const FMetasoundFrontendNode* Node = InBuilder.AddNodeByClassName(InClassName, 1);
		return Node ? Node->GetID() : FGuid();
	}

	FGuid AddGraphInput(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName, FName InDataType, EMetasoundFrontendVertexAccessType InAccessType)
	{
		FMetasoundFrontendClassInput ClassInput;
		ClassInput.Name = InName;
		ClassInput.TypeName = InDataType;
		ClassInput.NodeID = FGuid::NewGuid();
		ClassInput.VertexID = FGuid::NewGuid();
		ClassInput.AccessType = InAccessType;
		const FMetasoundFrontendNode* Node = InBuilder.AddGraphInput(ClassInput);
		return Node ? Node->GetID() : FGuid();
	}

	FGuid AddGraphOutput(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName, FName InDataType)
	{
		FMetasoundFrontendClassOutput ClassOutput;
		ClassOutput.Name = InName;
		ClassOutput.TypeName = InDataType;
		ClassOutput.NodeID = FGuid::NewGuid();
		ClassOutput.VertexID = FGuid::NewGuid();
		ClassOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		const FMetasoundFrontendNode* Node = InBuilder.AddGraphOutput(ClassOutput);
		return Node ? Node->GetID() : FGuid();
	}

	FMetasoundFrontendEdge MakeEdge(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InToNodeID, FName InInputName)
	{
		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InFromNodeID, InOutputName);
		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InToNodeID, InInputName);
		if (!Output || !Input)
		{
			return FMetasoundFrontendEdge();
		}
		return FMetasoundFrontendEdge{ InFromNodeID, Output->VertexID, InToNodeID, Input->VertexID };
	}

	FMetasoundFrontendEdge MakeEdgeFromGraphInput(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InGraphInputNodeID,
		const FGuid& InToNodeID, FName InInputName)
	{
		const FMetasoundFrontendNode* GraphInputNode = InBuilder.FindNode(InGraphInputNodeID);
		const FMetasoundFrontendVertex* Input = InBuilder.FindNodeInput(InToNodeID, InInputName);
		if (!GraphInputNode || !Input || GraphInputNode->Interface.Outputs.IsEmpty())
		{
			return FMetasoundFrontendEdge();
		}
		return FMetasoundFrontendEdge{ InGraphInputNodeID, GraphInputNode->Interface.Outputs[0].VertexID, InToNodeID, Input->VertexID };
	}

	FMetasoundFrontendEdge MakeEdgeToGraphOutput(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InGraphOutputNodeID)
	{
		const FMetasoundFrontendVertex* Output = InBuilder.FindNodeOutput(InFromNodeID, InOutputName);
		const FMetasoundFrontendNode* GraphOutputNode = InBuilder.FindNode(InGraphOutputNodeID);
		if (!Output || !GraphOutputNode || GraphOutputNode->Interface.Inputs.IsEmpty())
		{
			return FMetasoundFrontendEdge();
		}
		return FMetasoundFrontendEdge{ InFromNodeID, Output->VertexID, InGraphOutputNodeID, GraphOutputNode->Interface.Inputs[0].VertexID };
	}

	bool AddValidEdge(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge)
	{
		if (!InEdge.FromNodeID.IsValid() || !InBuilder.CanAddEdge(InEdge))
		{
			return false;
		}

		FMetasoundFrontendEdge NewEdge = InEdge;
		InBuilder.AddEdge(MoveTemp(NewEdge));
		return true;
	}

	FConnectabilityWithInference GetConnectabilityWithInference(const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FMetasoundFrontendEdge& InEdge)
	{
		FConnectabilityWithInference Result;
		static_cast<Frontend::FConnectability&>(Result) = InBuilder.GetConnectability(InEdge, nullptr, &Result.InferredVertexDataTypes);
		return Result;
	}

	bool ReplaceEdge(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge)
	{
		if (!InEdge.FromNodeID.IsValid())
		{
			return false;
		}

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return InBuilder.TryAddEdgeWithDataTypeInference(InEdge, true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	bool SetDataTypeThroughConfiguration(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InVertexName,
		EVertexDirection InDirection, FName InDataType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		const FMetasoundFrontendClass* Class = Node ? InBuilder.FindDependency(Node->ClassID) : nullptr;
		if (!Class || !Node->Configuration.IsValid())
		{
			return false;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bSet =
			Configuration.GetMutable().TrySetVertexDataType(*Class, *Node, InVertexName, InDirection, InDataType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		return bSet && InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}

	bool EditProbeConfiguration(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID,
		TFunctionRef<void(FMetaSoundInferenceProbeTestNodeConfiguration&)> InEdit)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		if (!Node)
		{
			return false;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
		FMetaSoundInferenceProbeTestNodeConfiguration* Probe = Configuration.GetMutablePtr<FMetaSoundInferenceProbeTestNodeConfiguration>();
		if (!Probe)
		{
			return false;
		}

		InEdit(*Probe);
		return InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}

	FNodeSnapshot TakeNodeSnapshot(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		FNodeSnapshot Snapshot;
		if (const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID))
		{
			Snapshot.bFound = true;
			Snapshot.Configuration = Node->Configuration;
			Snapshot.ClassInterfaceOverride = Node->ClassInterfaceOverride;
			Snapshot.Interface = Node->Interface;
			Snapshot.InputLiterals = Node->InputLiterals;
		}
		return Snapshot;
	}

	TArray<FString> DiffNodeSnapshot(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FNodeSnapshot& InSnapshot)
	{
		using namespace FixturesPrivate;

		TArray<FString> Differences;
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		if (!Node || !InSnapshot.bFound)
		{
			Differences.Add(TEXT("The node or its snapshot is missing"));
			return Differences;
		}

		if (!(Node->Configuration == InSnapshot.Configuration))
		{
			Differences.Add(TEXT("The configuration differs"));
		}

		if (!(Node->ClassInterfaceOverride == InSnapshot.ClassInterfaceOverride))
		{
			Differences.Add(TEXT("The stored class interface override differs"));
		}

		if (!HaveSameVertices(Node->Interface.Inputs, InSnapshot.Interface.Inputs))
		{
			Differences.Add(FString::Printf(TEXT("The inputs differ: %s, was %s"), *DescribeVertices(Node->Interface.Inputs),
				*DescribeVertices(InSnapshot.Interface.Inputs)));
		}

		if (!HaveSameVertices(Node->Interface.Outputs, InSnapshot.Interface.Outputs))
		{
			Differences.Add(FString::Printf(TEXT("The outputs differ: %s, was %s"), *DescribeVertices(Node->Interface.Outputs),
				*DescribeVertices(InSnapshot.Interface.Outputs)));
		}

		bool bSameLiterals = (Node->InputLiterals.Num() == InSnapshot.InputLiterals.Num());
		for (const FMetasoundFrontendVertexLiteral& Literal : InSnapshot.InputLiterals)
		{
			const FMetasoundFrontendVertexLiteral* Current = Node->InputLiterals.FindByPredicate(
				[&Literal](const FMetasoundFrontendVertexLiteral& InLiteral)
			{
				return InLiteral.VertexID == Literal.VertexID;
			});
			bSameLiterals &= (Current && (Current->Value == Literal.Value));
		}

		if (!bSameLiterals)
		{
			Differences.Add(TEXT("The input literals differ"));
		}

		return Differences;
	}

	TArray<FString> FindTemplateOverrideProblems(const FMetasoundFrontendNode& InNode)
	{
		TArray<FString> Problems;
		const FMetasoundFrontendClassInterface* Override = InNode.ClassInterfaceOverride.GetPtr();
		if (!Override)
		{
			Problems.Add(TEXT("The node stores no class interface override"));
			return Problems;
		}

		auto CheckVertices = [&Problems](const TArray<FMetasoundFrontendVertex>& InNodeVertices, const auto& InClassVertices,
			const TCHAR* InDirection)
		{
			if (InNodeVertices.Num() != InClassVertices.Num())
			{
				Problems.Add(FString::Printf(TEXT("The override has %d %s vertices and the node %d"), InClassVertices.Num(), InDirection,
					InNodeVertices.Num()));
				return;
			}

			for (int32 Index = 0; Index < InNodeVertices.Num(); ++Index)
			{
				const FMetasoundFrontendVertex& NodeVertex = InNodeVertices[Index];
				const FMetasoundFrontendClassVertex& ClassVertex = InClassVertices[Index];
				if ((ClassVertex.Name != NodeVertex.Name) || (ClassVertex.TypeName != NodeVertex.TypeName))
				{
					Problems.Add(FString::Printf(TEXT("The override's %s %s of data type %s is not the node's %s of data type %s"), InDirection,
						*ClassVertex.Name.ToString(), *ClassVertex.TypeName.ToString(), *NodeVertex.Name.ToString(),
						*NodeVertex.TypeName.ToString()));
				}
				if (ClassVertex.VertexID != NodeVertex.VertexID)
				{
					Problems.Add(FString::Printf(TEXT("The override's %s %s has another vertex ID than the node's"), InDirection,
						*NodeVertex.Name.ToString()));
				}
				if (ClassVertex.AccessType != EMetasoundFrontendVertexAccessType::Reference)
				{
					Problems.Add(FString::Printf(TEXT("The override's %s %s is not accessed by reference"), InDirection,
						*NodeVertex.Name.ToString()));
				}
			}
		};
		CheckVertices(InNode.Interface.Inputs, Override->Inputs, TEXT("input"));
		CheckVertices(InNode.Interface.Outputs, Override->Outputs, TEXT("output"));
		return Problems;
	}

	TArray<FMetasoundFrontendEdge> GetSortedEdges(const FMetaSoundFrontendDocumentBuilder& InBuilder)
	{
		TArray<FMetasoundFrontendEdge> Edges = InBuilder.FindConstBuildGraphChecked().Edges;
		Algo::Sort(Edges, [](const FMetasoundFrontendEdge& InLHS, const FMetasoundFrontendEdge& InRHS)
		{
			if (InLHS.FromNodeID != InRHS.FromNodeID)
			{
				return InLHS.FromNodeID < InRHS.FromNodeID;
			}

			if (InLHS.FromVertexID != InRHS.FromVertexID)
			{
				return InLHS.FromVertexID < InRHS.FromVertexID;
			}

			if (InLHS.ToNodeID != InRHS.ToNodeID)
			{
				return InLHS.ToNodeID < InRHS.ToNodeID;
			}
			return InLHS.ToVertexID < InRHS.ToVertexID;
		});
		return Edges;
	}

	FScopedBuilderEventRecorder::FScopedBuilderEventRecorder(FMetaSoundFrontendDocumentBuilder& InBuilder)
		: Builder(InBuilder)
		, PageID(InBuilder.GetBuildPageID())
	{
		Frontend::FGraphModifyDelegates& GraphDelegates = Builder.GetDocumentDelegates().FindGraphDelegatesChecked(PageID);

		ConfigurationHandle = GraphDelegates.NodeDelegates.OnNodeConfigurationUpdated.AddLambda([this](int32 InNodeIndex)
		{
			Kinds.Add(TEXT("ConfigurationUpdated"));
			NodeIDs.Add(Builder.GetConstDocumentChecked().RootGraph.FindConstGraphChecked(PageID).Nodes[InNodeIndex].GetID());
			Edges.Add(FMetasoundFrontendEdge());
		});

		EdgeAddedHandle = GraphDelegates.EdgeDelegates.OnEdgeAdded.AddLambda([this](int32 InEdgeIndex)
		{
			Kinds.Add(TEXT("EdgeAdded"));
			NodeIDs.Add(FGuid());
			Edges.Add(Builder.GetConstDocumentChecked().RootGraph.FindConstGraphChecked(PageID).Edges[InEdgeIndex]);
		});

		// Broadcast before the edge is removed, so it can still be read.
		EdgeRemovedHandle = GraphDelegates.EdgeDelegates.OnRemoveSwappingEdge.AddLambda([this](int32 InEdgeIndex, int32 /*InLastIndex*/)
		{
			Kinds.Add(TEXT("EdgeRemoved"));
			NodeIDs.Add(FGuid());
			Edges.Add(Builder.GetConstDocumentChecked().RootGraph.FindConstGraphChecked(PageID).Edges[InEdgeIndex]);
		});
	}

	FScopedBuilderEventRecorder::~FScopedBuilderEventRecorder()
	{
		Frontend::FGraphModifyDelegates& GraphDelegates = Builder.GetDocumentDelegates().FindGraphDelegatesChecked(PageID);
		GraphDelegates.NodeDelegates.OnNodeConfigurationUpdated.Remove(ConfigurationHandle);
		GraphDelegates.EdgeDelegates.OnEdgeAdded.Remove(EdgeAddedHandle);
		GraphDelegates.EdgeDelegates.OnRemoveSwappingEdge.Remove(EdgeRemovedHandle);
	}

	int32 FScopedBuilderEventRecorder::Count(const TCHAR* InKind) const
	{
		int32 NumEvents = 0;
		for (const FString& Kind : Kinds)
		{
			NumEvents += (Kind == InKind) ? 1 : 0;
		}
		return NumEvents;
	}

	int32 FScopedBuilderEventRecorder::Find(const TCHAR* InKind) const
	{
		return Kinds.IndexOfByPredicate([InKind](const FString& InRecorded)
		{
			return InRecorded == InKind;
		});
	}
} // namespace Metasound::Test::NodeConfigInferenceFixtures

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundInferenceProbeTestNodeConfiguration::OverrideDefaultInterface(
	const FMetasoundFrontendClass& /*InNodeClass*/) const
{
	using namespace Metasound::Test::NodeConfigInferenceFixtures::FixturesPrivate;

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(
		FMetasoundFrontendClassInterface::GenerateClassInterface(CreateProbeVertexInterface(*this)));
}

bool FMetaSoundInferenceProbeTestNodeConfiguration::IsSettable(FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType) const
{
	using namespace Metasound;
	using namespace Metasound::Test::NodeConfigInferenceFixtures;

	const bool bIsSettableVertex = ((InVertexName == GetProbeInputName()) && (InDirection == EVertexDirection::Input))
		|| ((InVertexName == GetProbeOutputName()) && (InDirection == EVertexDirection::Output));
	return bIsSettableVertex && (InDataType.IsNone() || GetProbeDataTypes().Contains(InDataType));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundInferenceProbeTestNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound::Test::NodeConfigInferenceFixtures;

	if (!IsSettable(InVertexName, InDirection, NAME_None))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}
	return FMetaSoundFrontendSettableDataTypes::MakeListed(GetProbeDataTypes(), true);
}

bool FMetaSoundInferenceProbeTestNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Test::NodeConfigInferenceFixtures;

	FProbeState& State = GetProbeState();
	++State.NumCanSetCalls;
	State.Calls.Add(TEXT("CanSet"));

	if (!IsSettable(InVertexName, InDirection, InDataType))
	{
		return false;
	}

	OutResolution.DataType = InDataType;

	const FMetasoundFrontendClassInterface& CurrentInterface = InClass.GetInterfaceForNode(InNode);
	const bool bHasDataType = !InDataType.IsNone();
	const bool bResolvesDataType = bHasDataType && (State.ResolveDataTypeAfterNumCanSetCalls != INDEX_NONE)
		&& (State.NumCanSetCalls > State.ResolveDataTypeAfterNumCanSetCalls);
	const FName ReportedDataType = bResolvesDataType ? State.ResolvedDataType : InDataType;

	auto AddChange = [&OutResolution](FName InChangedName, EVertexDirection InChangedDirection, FName InChangedDataType,
		EMetasoundFrontendVertexAccessType InAccessType, EMetaSoundFrontendVertexChangeKind InKind)
	{
		OutResolution.Changes.Add({ InChangedName, InChangedDirection, InChangedDataType, InAccessType, InKind });
	};

	const EMetasoundFrontendVertexAccessType InputAccessType = (bHasDataType && bTypedInputIsValue)
		? EMetasoundFrontendVertexAccessType::Value
		: EMetasoundFrontendVertexAccessType::Reference;
	AddChange(GetProbeInputName(), EVertexDirection::Input, ReportedDataType, InputAccessType, EMetaSoundFrontendVertexChangeKind::Retyped);
	AddChange(GetProbeOutputName(), EVertexDirection::Output, ReportedDataType, EMetasoundFrontendVertexAccessType::Reference,
		EMetaSoundFrontendVertexChangeKind::Retyped);

	const FMetasoundFrontendClassVertex* CurrentExtra =
		FixturesPrivate::FindClassVertex(CurrentInterface, GetProbeExtraOutputName(), EVertexDirection::Output);
	if (bHasDataType && bRemoveExtraOutputWhenTyped && CurrentExtra)
	{
		AddChange(GetProbeExtraOutputName(), EVertexDirection::Output, CurrentExtra->TypeName, CurrentExtra->AccessType,
			EMetaSoundFrontendVertexChangeKind::Removed);
	}
	else if (bExtraOutputFollowsDataType)
	{
		AddChange(GetProbeExtraOutputName(), EVertexDirection::Output, bHasDataType ? ReportedDataType : GetMetasoundDataTypeName<float>(),
			EMetasoundFrontendVertexAccessType::Reference, EMetaSoundFrontendVertexChangeKind::Retyped);
	}

	const bool bHasAddedOutput =
		FixturesPrivate::FindClassVertex(CurrentInterface, GetProbeAddedOutputName(), EVertexDirection::Output) != nullptr;
	if (bHasDataType && bAddOutputWhenTyped && !bHasAddedOutput)
	{
		AddChange(GetProbeAddedOutputName(), EVertexDirection::Output, GetMetasoundDataTypeName<float>(),
			EMetasoundFrontendVertexAccessType::Reference, EMetaSoundFrontendVertexChangeKind::Added);
	}
	return true;
}

bool FMetaSoundInferenceProbeTestNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	using namespace Metasound::Test::NodeConfigInferenceFixtures;

	// TrySetVertexDataType resolves before it applies. That resolve is part of the set, so it comes off the can-set count.
	FProbeState& State = GetProbeState();
	--State.NumCanSetCalls;
	State.Calls.Pop();
	++State.NumTrySetCalls;
	State.Calls.Add(TEXT("TrySet"));

	if (State.bRefuseTrySet)
	{
		return false;
	}

	const bool bResolvesDataType = !InResolution.DataType.IsNone() && (State.ResolveDataTypeAfterNumCanSetCalls != INDEX_NONE)
		&& (State.NumCanSetCalls >= State.ResolveDataTypeAfterNumCanSetCalls);
	DataType = bResolvesDataType ? State.ResolvedDataType : InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
