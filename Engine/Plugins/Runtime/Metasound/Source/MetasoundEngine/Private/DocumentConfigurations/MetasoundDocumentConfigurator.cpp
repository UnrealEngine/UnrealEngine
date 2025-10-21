// Copyright Epic Games, Inc. All Rights Reserved.

#include "DocumentConfigurations/MetasoundDocumentConfigurator.h"

#include "MetasoundAssetSubsystem.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "Algo/Transform.h"


#if WITH_EDITORONLY_DATA
namespace Metasound::Engine
{
	FDocumentConfigurator::FDocumentConfigurator(const FDocumentConfigurator::FArgs& Args)
#if WITH_EDITORONLY_DATA
		: Offset(Args.Offset)
#endif // WITH_EDITORONLY_DATA
	{
		checkf(Args.Builder, TEXT("Builder must be supplied via document configurator arguments"));
		UObject& MetaSoundObject = Args.Builder->CastDocumentObjectChecked<UObject>();
		Builder.Reset(&FDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(MetaSoundObject));

		if (Args.bResetDoc)
		{
			ResetDocument();
		}
	}

	FDocumentConfigurator::~FDocumentConfigurator()
	{
		// Inject result is ignored because 1. the configurator has already reported success if its destroying,
		// and 2. the inject can fail if there are no inputs which is technically a valid situation.
		EMetaSoundBuilderResult InjectResult = EMetaSoundBuilderResult::Failed;
		constexpr bool bForceNodeCreation = false;
		Builder->InjectInputTemplateNodes(bForceNodeCreation, InjectResult);
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FInterface Interface)
	{
		const bool bSucceeded = Builder->GetBuilder().ModifyInterfaces(Frontend::FModifyInterfaceOptions(
			{ }, // None removed
			{ Interface.Version }
		));

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = bSucceeded ? EMetaSoundBuilderResult::Succeeded : EMetaSoundBuilderResult::Failed;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FInput Input)
	{
		using namespace Frontend;

		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		FMetaSoundBuilderNodeOutputHandle Node = Builder->AddGraphInputNode(Input.Name, Input.DataType, MoveTemp(Input.DefaultValue), StepResult);
		if (StepResult == EMetaSoundBuilderResult::Succeeded)
		{
			Builder->SetNodeLocation(Node.NodeID, Input.Location + Offset, StepResult);
			if (StepResult == EMetaSoundBuilderResult::Failed)
			{
				Result = StepResult;
			}
		}
		else
		{
			Result = EMetaSoundBuilderResult::Failed;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FOutput Output)
	{
		using namespace Frontend;

		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		Builder->AddGraphOutputNode(Output.Name, Output.DataType, MoveTemp(Output.DefaultValue), StepResult);
		if (StepResult == EMetaSoundBuilderResult::Failed)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FNode Node)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		if (NodeNameToHandle.Contains(Node.Name))
		{
			UE_LOG(LogMetaSound, Error, TEXT("Node with name '%s' already exists. Failed to add node instance to MetaSound graph"), *Node.Name.ToString());
			Result = EMetaSoundBuilderResult::Failed;
		}
		else
		{
			FMetaSoundNodeHandle NodeHandle = Builder->AddNodeByClassName(Node.ClassName, StepResult);

			if (StepResult == EMetaSoundBuilderResult::Succeeded)
			{
				NodeNameToHandle.Add(Node.Name, NodeHandle);
				Builder->SetNodeLocation(NodeHandle, Node.Location + Offset, StepResult);
			}
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FEdge Edge)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		if (const FMetaSoundNodeHandle* OutputNodeHandle = NodeNameToHandle.Find(Edge.OutputNode))
		{
			if (const FMetaSoundNodeHandle* InputNodeHandle = NodeNameToHandle.Find(Edge.InputNode))
			{
				Builder->ConnectNodes(*OutputNodeHandle, Edge.Output, *InputNodeHandle, Edge.Input, StepResult);
			}
			else
			{
				UE_LOG(LogMetaSound, Error, TEXT("Failed to find input node with name '%s' to connect"), *Edge.InputNode.ToString());
				StepResult = EMetaSoundBuilderResult::Failed;
			}
		}
		else
		{
			UE_LOG(LogMetaSound, Error, TEXT("Failed to find output node with name '%s' to connect"), *Edge.OutputNode.ToString());
			StepResult = EMetaSoundBuilderResult::Failed;
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FEdgeFromInput Edge)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		if (const FMetaSoundNodeHandle* OutputNodeHandle = NodeNameToHandle.Find(Edge.Node))
		{
			Builder->ConnectGraphInputToNode(Edge.GraphInput, *OutputNodeHandle, Edge.NodeInput, StepResult);
			if (Result == EMetaSoundBuilderResult::Succeeded)
			{
				Result = StepResult;
			}
		}
		else
		{
			UE_LOG(LogMetaSound, Error, TEXT("Failed to find node with name '%s': Graph input to node input connection failed"), *Edge.Node.ToString());
			StepResult = EMetaSoundBuilderResult::Failed;
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Add(FDocumentConfigurator::FEdgeToOutput Edge)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;

		if (const FMetaSoundNodeHandle* OutputNodeHandle = NodeNameToHandle.Find(Edge.Node))
		{
			Builder->ConnectNodeToGraphOutput(*OutputNodeHandle, Edge.NodeOutput, Edge.GraphOutput, StepResult);
			if (Result == EMetaSoundBuilderResult::Succeeded)
			{
				Result = StepResult;
			}
		}
		else
		{
			UE_LOG(LogMetaSound, Error, TEXT("Failed to find node with name '%s': Graph output to node iutput connection failed"), *Edge.Node.ToString());
			StepResult = EMetaSoundBuilderResult::Failed;
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::AddInternal(TArray<FDocumentConfigurator::FInterface> Interfaces)
	{
		TArray<FMetasoundFrontendVersion> Versions;
		Algo::Transform(Interfaces, Versions, [](const FInterface& Interface) { return Interface.Version; });
		const bool bSucceeded = Builder->GetBuilder().ModifyInterfaces(Frontend::FModifyInterfaceOptions(
			{ }, // None removed
			{ Versions }
		));

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = bSucceeded ? EMetaSoundBuilderResult::Succeeded : EMetaSoundBuilderResult::Failed;
		}

		return *this;
	}

	UMetaSoundBuilderBase& FDocumentConfigurator::GetBuilder()
	{
		return *Builder.Get();
	}
	
#if WITH_EDITORONLY_DATA
	void FDocumentConfigurator::Reflect(const FMetasoundFrontendGraphLayer& InLayer, FString& OutCode)
	{
		TMap<FGuid, const FMetasoundFrontendClass*> Dependencies;
		Algo::Transform(InLayer.Dependencies, Dependencies, [](const FMetasoundFrontendClass& Dependency)
		{
			return TPair<FGuid, const FMetasoundFrontendClass*>(Dependency.ID, &Dependency);
		});

		TSet<FString> NodeInstanceNames;

		struct FConfigNodeInfo
		{
			FString InstanceName;
			const FMetasoundFrontendNode* Node = nullptr;
		};
		TMap<FGuid, FConfigNodeInfo> NodeIDToInfo;

		FMetaSoundAssetManager& AssetManager = FMetaSoundAssetManager::GetChecked();

		OutCode.Reset();

		OutCode += TEXT("using FDC = FDocumentConfigurator;\n");
		OutCode += TEXT("FDC Configurator(OutBuilder);\n");

		auto CacheNodeInfo = [&NodeInstanceNames, &NodeIDToInfo](const FMetasoundFrontendClassName& ClassName, const FMetasoundFrontendNode& Node)
		{
			FString BaseName = ClassName.Name.ToString();
			int32 Index = 0;
			FString FullName = BaseName;
			while (NodeInstanceNames.Contains(FullName))
			{
				FullName = FString::Printf(TEXT("%s_%i"), *BaseName, ++Index);
			}
			NodeInstanceNames.Add(FullName);
			NodeIDToInfo.Add(Node.GetID(), FConfigNodeInfo { .InstanceName = FullName, .Node = &Node });
			return FullName;
		};

		OutCode += TEXT("\n// Nodes\n");
		OutCode += TEXT("Configurator.Add<FDC::FNode>(\n{\n");

		for (const FMetasoundFrontendNode& Node : InLayer.Graph.Nodes)
		{
			if (const FMetasoundFrontendClass* Dependency = Dependencies.FindRef(Node.ClassID); Dependency && Dependency->Metadata.GetType() == EMetasoundFrontendClassType::External)
			{
				FVector2D Location = FVector2D::Zero();
				if (!Node.Style.Display.Locations.IsEmpty())
				{
					Location = Node.Style.Display.Locations.Array().Last().Value;
				}

				const FMetasoundFrontendClassName& ClassName = Dependency->Metadata.GetClassName();
				FString ClassInfo;
				if (AssetManager.IsAssetClass(Dependency->Metadata))
				{
					const FTopLevelAssetPath AssetPath = AssetManager.FindAssetPath(FMetaSoundAssetKey(Dependency->Metadata));
					check(AssetPath.IsValid());
					ClassInfo = FString::Printf(TEXT(".AssetPath = \"%s\""), *AssetPath.ToString());
				}
				else
				{
					ClassInfo = FString::Printf(TEXT(".ClassName = \"%s\""), *ClassName.ToString());
				}

				OutCode += FString::Printf(
					TEXT("\t{ .Name = \"%s\", %s, .Location = FVector2D(%.0ff, %.0ff) },\n"),
					*CacheNodeInfo(ClassName, Node),
					*ClassInfo,
					Location.X,
					Location.Y
				);
			}
		}
		OutCode += TEXT("});\n");

		if (!InLayer.Graph.Edges.IsEmpty())
		{
			OutCode += TEXT("\n// Edges\n");
			OutCode += TEXT("Configurator.Add<FDC::FEdge>(\n{\n");

			for (const FMetasoundFrontendEdge& Edge : InLayer.Graph.Edges)
			{
				if (const FConfigNodeInfo* FromNodeInfo = NodeIDToInfo.Find(Edge.FromNodeID))
				{
					const FMetasoundFrontendNode* FromNode = FromNodeInfo->Node;
					check(FromNode);

					auto IsFromVertex = [&Edge](const FMetasoundFrontendVertex& Vertex) { return Vertex.VertexID == Edge.FromVertexID; };
					const FMetasoundFrontendVertex* FromVertex = FromNode->Interface.Outputs.FindByPredicate(IsFromVertex);
					if (!FromVertex)
					{
						continue;
					}

					if (const FConfigNodeInfo* ToNodeInfo = NodeIDToInfo.Find(Edge.ToNodeID))
					{
						const FMetasoundFrontendNode* ToNode = ToNodeInfo->Node;
						check(ToNode);

						auto IsToVertex = [&Edge](const FMetasoundFrontendVertex& Vertex) { return Vertex.VertexID == Edge.ToVertexID; };
						const FMetasoundFrontendVertex* ToVertex = ToNode->Interface.Inputs.FindByPredicate(IsToVertex);
						if (!ToVertex)
						{
							continue;
						}

						OutCode += FString::Printf(
							TEXT("\t{ .OutputNode = \"%s\", .Output = \"%s\", .InputNode = \"%s\", .Input = \"%s\" },\n"),
							*FromNodeInfo->InstanceName,
							*FromVertex->Name.ToString(),
							*ToNodeInfo->InstanceName,
							*ToVertex->Name.ToString()
						);
					}
				}
			}
			OutCode += TEXT("});\n");
		}
	}
#endif // WITH_EDITORONLY_DATA

	FDocumentConfigurator& FDocumentConfigurator::ResetDocument()
	{
		using namespace Frontend;

		FMetaSoundFrontendDocumentBuilder& FrontendBuilder = Builder->GetBuilder();
		TSharedRef<FDocumentModifyDelegates> ModifyDelegates = MakeShared<FDocumentModifyDelegates>(FrontendBuilder.GetDocumentDelegates());
		FrontendBuilder.ClearDocument(ModifyDelegates);

		FrontendBuilder.SetIsGraphEditable(false);

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Set(FDocumentConfigurator::FInputLocation Location)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;
		if (const FMetaSoundNodeHandle InputNode = Builder->FindGraphInputNode(Location.Name, StepResult); StepResult == EMetaSoundBuilderResult::Succeeded)
		{
			Builder->SetNodeLocation(InputNode, Location.Location + Offset, StepResult);
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	FDocumentConfigurator& FDocumentConfigurator::Set(FDocumentConfigurator::FNodeInputDefault Input)
	{
		EMetaSoundBuilderResult StepResult = EMetaSoundBuilderResult::Failed;
		if (const FMetaSoundNodeHandle* NodeHandle = NodeNameToHandle.Find(Input.Node))
		{
			FMetaSoundBuilderNodeInputHandle InputHandle = Builder->FindNodeInputByName(*NodeHandle, Input.Input, StepResult);
			if (StepResult == EMetaSoundBuilderResult::Succeeded)
			{
				Builder->SetNodeInputDefault(InputHandle, Input.Value, StepResult);
			}
		}

		if (Result == EMetaSoundBuilderResult::Succeeded)
		{
			Result = StepResult;
		}

		return *this;
	}

	bool FDocumentConfigurator::Succeeded() const
	{
		return Result == EMetaSoundBuilderResult::Succeeded;
	}
} // namespace Metasound::Engine
#endif // WITH_EDITORONLY_DATA
