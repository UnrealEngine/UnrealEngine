// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundFrontendGraphBuilder.h"

#include "MetasoundFrontendGraph.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/TopologicalSort.h"
#include "Algo/Transform.h"
#include "CoreMinimal.h"
#include "CoreGlobals.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendNodeTemplateRegistry.h"
#include "MetasoundFrontendProxyDataCache.h"
#include "MetasoundFrontendRegistries.h"
#include "MetasoundGraph.h"
#include "MetasoundLiteralNode.h"
#include "MetasoundLog.h"
#include "MetasoundNodeInterface.h"

namespace Metasound::Frontend
{
	namespace GraphBuilderPrivate
	{
		struct FDefaultLiteralData
		{
			FGuid DestinationNodeID;
			FGuid DestinationVertexID;
			FVertexName DestinationVertexKey;
			FName TypeName;
			FLiteralNodeConstructorParams InitParams;
		};

		// Map of Input VertexID to variable data required to construct and connect default variable
		using FNodeIDVertexID = TTuple<FGuid, FGuid>;
		using FDependencyByIDMap = TMap<FGuid, const FMetasoundFrontendClass*>;
		using FSharedNodeByIDMap = TMap<FGuid, TSharedPtr<const INode>>;
		using FDefaultInputByIDMap = TMap<FNodeIDVertexID, FDefaultLiteralData>;

		// Context used throughout entire graph build process
		// (for both a root and nested subgraphs)
		struct FBuildContext
		{
			FString DebugAssetName;
			FDependencyByIDMap FrontendClasses;
			FSharedNodeByIDMap Graphs;
			const Frontend::IDataTypeRegistry& DataTypeRegistry;
			const Frontend::FProxyDataCache& ProxyDataCache;
			FGuid GraphId;
		};

		// Transient context used for building a specific graph
		struct FBuildGraphContext
		{
			TUniquePtr<FFrontendGraph> Graph;
			const FMetasoundFrontendGraphClass& GraphClass;
			const FMetasoundFrontendGraph& PagedGraph;
			FBuildContext& BuildContext;
			FDefaultInputByIDMap DefaultInputs;
		};


		FNodeInitData CreateNodeInitData(const FMetasoundFrontendNode& InNode)
		{
			FNodeInitData InitData;

			InitData.InstanceName = InNode.Name;
			InitData.InstanceID = InNode.GetID();

			return InitData;
		}

		template <typename ResolveType>
		FGuid ResolveTargetPageID(const ResolveType& InToResolve)
		{
			// Registry is not available in tests, so for now resolution is considered successful at this level
			// if registry is not initialized and providing a resolved page ID. TODO: Add a test implementation
			// that returns the default page (or whatever page behavior is desired for testing).
			if (IDocumentBuilderRegistry* BuilderRegistry = IDocumentBuilderRegistry::Get())
			{
				return IDocumentBuilderRegistry::GetChecked().ResolveTargetPageID(InToResolve);
			}

			return Frontend::DefaultPageID;
		}

		const FMetasoundFrontendLiteral* FindLiteralForInputVertex(const FVertexName& InVertexName, const FMetasoundFrontendNode& InNode, const FMetasoundFrontendClassInput& InNodeClassInput)
		{
			using namespace Frontend;

			// Default value priority is:
			// 1. A value set directly on the node
			// 2. A default value of the owning graph
			// 3. A default value on the input node class.

			const FMetasoundFrontendLiteral* Literal = nullptr;

			// Check for default value directly on node.
			if (InNode.InputLiterals.Num())
			{
				const FMetasoundFrontendVertex* InputVertex = InNode.Interface.Inputs.FindByPredicate([&InVertexName](const FMetasoundFrontendVertex& Vertex) { return Vertex.Name == InVertexName; });
				if (ensure(InputVertex))
				{
					const FMetasoundFrontendVertexLiteral* VertexLiteral = InNode.InputLiterals.FindByPredicate([&InputVertex](const FMetasoundFrontendVertexLiteral& InVertexLiteral) { return InVertexLiteral.VertexID == InputVertex->VertexID; });
					if (VertexLiteral)
					{
						Literal = &VertexLiteral->Value;
					}
				}
			}

			// Check for default value on node class
			if (nullptr == Literal)
			{
				const FGuid PageID = GraphBuilderPrivate::ResolveTargetPageID(InNodeClassInput);
				const FMetasoundFrontendLiteral* DefaultLiteral = InNodeClassInput.FindConstDefault(PageID);
				if (ensure(DefaultLiteral))
				{
					if (DefaultLiteral->IsValid())
					{
						Literal = DefaultLiteral;
					}
				}
			}

			return Literal;
		}

		const FMetasoundFrontendVariable* FindVariableForVariableNode(const FMetasoundFrontendNode& InVariableNode, const FMetasoundFrontendGraph& InGraph)
		{
			const FGuid& DesiredID = InVariableNode.GetID();
			return InGraph.Variables.FindByPredicate([&](const FMetasoundFrontendVariable& InVar) { return InVar.VariableNodeID == DesiredID; });
		}

		TUniquePtr<INode> CreateVariableNode(const FBuildContext& InContext, const FMetasoundFrontendNode& InNode, const FMetasoundFrontendGraph& InGraph)
		{
			using namespace Metasound::Frontend;

			const FMetasoundFrontendVariable* FrontendVariable = FindVariableForVariableNode(InNode, InGraph);

			if (nullptr != FrontendVariable)
			{
				IDataTypeRegistry& DataTypeRegistry = IDataTypeRegistry::Get();
				const bool IsLiteralParsableByDataType = DataTypeRegistry.IsLiteralTypeSupported(FrontendVariable->TypeName, FrontendVariable->Literal.GetType());

				if (IsLiteralParsableByDataType)
				{
					FLiteral Literal = FrontendVariable->Literal.ToLiteral(FrontendVariable->TypeName, &InContext.DataTypeRegistry, &InContext.ProxyDataCache);

					FVariableNodeConstructorParams InitParams =
					{
						InNode.Name,
						InNode.GetID(),
						MoveTemp(Literal)
					};

					return DataTypeRegistry.CreateVariableNode(FrontendVariable->TypeName, MoveTemp(InitParams));
				}
				else
				{
					UE_LOG(LogMetaSound, Error, TEXT("Cannot create variable node [NodeID:%s]. [Variable:%s] cannot be constructed with the provided literal type."), *InNode.GetID().ToString(), *FrontendVariable->Name.ToString());
				}
			}
			else
			{
				UE_LOG(LogMetaSound, Error, TEXT("Cannot create variable node [NodeID:%s]. No variable found for variable node."), *InNode.GetID().ToString());
			}

			return TUniquePtr<INode>(nullptr);
		}

		const FMetasoundFrontendLiteral* FindInputLiteralForInputNode(const FMetasoundFrontendNode& InInputNode, const FMetasoundFrontendClass& InInputNodeClass, const FMetasoundFrontendClassInput& InOwningGraphClassInput)
		{
			using namespace Frontend;

			// Default value priority is:
			// 1. A value set directly on the node
			// 2. A default value of the owning graph
			// 3. A default value on the input node class.

			const FMetasoundFrontendLiteral* Literal = nullptr;

			// Check for default value directly on node.
			if (ensure(InInputNode.Interface.Inputs.Num() == 1))
			{
				const FMetasoundFrontendVertex& InputVertex = InInputNode.Interface.Inputs[0];

				// Find input literal matching VertexID
				const FMetasoundFrontendVertexLiteral* VertexLiteral = InInputNode.InputLiterals.FindByPredicate(
					[&](const FMetasoundFrontendVertexLiteral& InVertexLiteral)
					{
						return InVertexLiteral.VertexID == InputVertex.VertexID;
					}
				);

				if (nullptr != VertexLiteral)
				{
					Literal = &VertexLiteral->Value;
				}
			}

			// Check for default value on owning graph.
			if (nullptr == Literal)
			{
				// Find Class Default that is not invalid
				const FGuid PageID = GraphBuilderPrivate::ResolveTargetPageID(InOwningGraphClassInput);
				const FMetasoundFrontendLiteral& DefaultLiteral = InOwningGraphClassInput.FindConstDefaultChecked(PageID);
				if (DefaultLiteral.IsValid())
				{
					Literal = &DefaultLiteral;
				}
			}

			// Check for default value on input node class
			if (nullptr == Literal && ensure(InInputNodeClass.Interface.Inputs.Num() == 1))
			{
				const FMetasoundFrontendClassInput& InputNodeClassInput = InInputNodeClass.Interface.Inputs.Last();
				const FGuid PageID = GraphBuilderPrivate::ResolveTargetPageID(InputNodeClassInput);
				const FMetasoundFrontendLiteral& DefaultLiteral = InputNodeClassInput.FindConstDefaultChecked(PageID);
				if (DefaultLiteral.IsValid())
				{
					Literal = &DefaultLiteral;
				}
			}

			return Literal;
		}


		TUniquePtr<INode> CreateInputNode(const FBuildContext& InContext, const FMetasoundFrontendNode& InNode, const FMetasoundFrontendClass& InClass, const FMetasoundFrontendClassInput& InOwningGraphClassInput)
		{
			using namespace Metasound::Frontend;

			const FMetasoundFrontendLiteral* FrontendLiteral = FindInputLiteralForInputNode(InNode, InClass, InOwningGraphClassInput);

			if (nullptr != FrontendLiteral)
			{
				if (ensure(InNode.Interface.Inputs.Num() == 1))
				{
					IDataTypeRegistry& DataTypeRegistry = IDataTypeRegistry::Get();
					const FMetasoundFrontendVertex& InputVertex = InNode.Interface.Inputs[0];

					const bool IsLiteralParsableByDataType = DataTypeRegistry.IsLiteralTypeSupported(InputVertex.TypeName, FrontendLiteral->GetType());

					if (IsLiteralParsableByDataType)
					{
						FLiteral Literal = FrontendLiteral->ToLiteral(InputVertex.TypeName, &InContext.DataTypeRegistry, &InContext.ProxyDataCache);

						FInputNodeConstructorParams InitParams =
						{
							InNode.Name,
							InNode.GetID(),
							InputVertex.Name,
							MoveTemp(Literal)
						};

						ensureAlwaysMsgf(InOwningGraphClassInput.AccessType != EMetasoundFrontendVertexAccessType::Unset, TEXT("Graph Class Input cannot be set to access type of 'Unset'"));
						if (InOwningGraphClassInput.AccessType == EMetasoundFrontendVertexAccessType::Reference)
						{
							return DataTypeRegistry.CreateInputNode(InputVertex.TypeName, MoveTemp(InitParams));
						}
						else // InOwningGraphClassInput.AccessType == EMetasoundFrontendVertexAccessType::Value
						{
							return DataTypeRegistry.CreateConstructorInputNode(InputVertex.TypeName, MoveTemp(InitParams));
						}
					}
					else
					{
						UE_LOG(LogMetaSound, Error, TEXT("Cannot create input node [NodeID:%s]. [Vertex:%s] cannot be constructed with the provided literal type."), *InNode.GetID().ToString(), *InputVertex.Name.ToString());
					}
				}
			}
			else
			{
				UE_LOG(LogMetaSound, Error, TEXT("Cannot create input node [NodeID:%s]. No default literal set for input node."), *InNode.GetID().ToString());
			}

			return TUniquePtr<INode>(nullptr);
		}

		TArray<FDefaultLiteralData> GetInputDefaultLiteralData(const FBuildContext& InContext, const FMetasoundFrontendNode& InNode, const FNodeInitData& InInitData, const TSet<FNodeIDVertexID>& InEdgeDestinations)
		{
			TArray<FDefaultLiteralData> DefaultLiteralData;

			TArray<FMetasoundFrontendVertex> InputVertices = InNode.Interface.Inputs;
			for (const FMetasoundFrontendVertexLiteral& Literal : InNode.InputLiterals)
			{
				FLiteralNodeConstructorParams InitParams;
				FName TypeName;

				FGuid VertexID = Literal.VertexID;
				FVertexName DestinationVertexName;
				bool bRequiresDefault = false;
				auto RemoveAndBuildParams = [&](const FMetasoundFrontendVertex& Vertex)
				{
					if (Vertex.VertexID == VertexID)
					{
						// Only build params and forward along to connect to dynamically generated
						// literal node if edge is not explicitly connected to vertex as destination.
						bRequiresDefault = !InEdgeDestinations.Contains({InNode.GetID(), Vertex.VertexID});
						if (bRequiresDefault)
						{
							InitParams.Literal = Literal.Value.ToLiteral(Vertex.TypeName, &InContext.DataTypeRegistry, &InContext.ProxyDataCache);
							InitParams.InstanceID = Frontend::CreateLocallyUniqueId();
							InitParams.NodeName = "Literal";
							TypeName = Vertex.TypeName;

							DestinationVertexName = Vertex.Name;
						}

						return true;
					}

					return false;
				};

				const bool bRemoved = InputVertices.RemoveAllSwap(RemoveAndBuildParams, EAllowShrinking::No) > 0;
				if (ensure(bRemoved))
				{
					if (bRequiresDefault)
					{
						DefaultLiteralData.Emplace(FDefaultLiteralData
							{
								InNode.GetID(),
								VertexID,
								DestinationVertexName,
								TypeName,
								MoveTemp(InitParams)
							});
					}
				}
			}

			return DefaultLiteralData;
		}


		TUniquePtr<INode> CreateOutputNode(const FBuildContext& InContext, const FMetasoundFrontendNode& InNode, const FMetasoundFrontendClass& InClass, FBuildGraphContext& InGraphContext, const TSet<FNodeIDVertexID>& InEdgeDestinations)
		{
			using namespace Metasound::Frontend;

			check(InClass.Metadata.GetType() == EMetasoundFrontendClassType::Output);
			check(InNode.ClassID == InClass.ID);

			if (ensure(InNode.Interface.Outputs.Num() == 1))
			{
				const FMetasoundFrontendVertex& OutputVertex = InNode.Interface.Outputs[0];

				FOutputNodeConstructorParams InitParams =
				{
					InNode.Name,
					InNode.GetID(),
					OutputVertex.Name
				};

				{
					const FNodeInitData InitData = GraphBuilderPrivate::CreateNodeInitData(InNode);
					TArray<FDefaultLiteralData> DefaultLiteralData = GetInputDefaultLiteralData(InContext, InNode, InitData, InEdgeDestinations);
					for (FDefaultLiteralData& Data : DefaultLiteralData)
					{
						InGraphContext.DefaultInputs.Emplace(FNodeIDVertexID { InNode.GetID(), Data.DestinationVertexID }, MoveTemp(Data));
					}
				}

				ensure(InClass.Interface.Outputs.Num() == 1);
				if (InClass.Interface.Outputs[0].AccessType == EMetasoundFrontendVertexAccessType::Reference)
				{
					return IDataTypeRegistry::Get().CreateOutputNode(OutputVertex.TypeName, MoveTemp(InitParams));
				}
				else // InClass.Interface.Outputs[0].AccessType == EMetasoundFrontendVertexAccessType::Value
				{
					return IDataTypeRegistry::Get().CreateConstructorOutputNode(OutputVertex.TypeName, MoveTemp(InitParams));
				}
			}
			return TUniquePtr<INode>(nullptr);
		}

		TUniquePtr<INode> CreateExternalNode(const FBuildContext& InContext, const FMetasoundFrontendNode& InNode, const FMetasoundFrontendClass& InClass, FBuildGraphContext& InGraphContext, const TSet<FNodeIDVertexID>& InEdgeDestinations)
		{
			using namespace Frontend;

			check(InNode.ClassID == InClass.ID);

			const FNodeInitData InitData = GraphBuilderPrivate::CreateNodeInitData(InNode);
			{
				TArray<FDefaultLiteralData> DefaultLiteralData = GetInputDefaultLiteralData(InContext, InNode, InitData, InEdgeDestinations);
				for (FDefaultLiteralData& Data : DefaultLiteralData)
				{
					InGraphContext.DefaultInputs.Emplace(FNodeIDVertexID{ InNode.GetID(), Data.DestinationVertexID }, MoveTemp(Data));
				}
			}

			// TODO: handle check to see if node interface conforms to class interface here. 
			// TODO: check to see if external object supports class interface.

			const FNodeRegistryKey Key = FNodeRegistryKey(InClass.Metadata);
			return FMetasoundFrontendRegistryContainer::Get()->CreateNode(Key, InitData);
		}

		const FMetasoundFrontendClassInput* FindClassInputForInputNode(const FMetasoundFrontendGraphClass& InOwningGraph, const FMetasoundFrontendNode& InInputNode)
		{
			// Input nodes should have exactly one input.
			if (ensure(InInputNode.Interface.Inputs.Num() == 1))
			{
				const FName& TypeName = InInputNode.Interface.Inputs[0].TypeName;

				auto IsMatchingInput = [&](const FMetasoundFrontendClassInput& GraphInput)
				{
					return (InInputNode.GetID() == GraphInput.NodeID);
				};

				return InOwningGraph.Interface.Inputs.FindByPredicate(IsMatchingInput);
			}
			return nullptr;
		}

		const FMetasoundFrontendClassOutput* FindClassOutputForOutputNode(const FMetasoundFrontendGraphClass& InOwningGraph, const FMetasoundFrontendNode& InOutputNode)
		{
			// Output nodes should have exactly one output
			if (ensure(InOutputNode.Interface.Outputs.Num() == 1))
			{
				const FName& TypeName = InOutputNode.Interface.Outputs[0].TypeName;

				auto IsMatchingOutput = [&](const FMetasoundFrontendClassOutput& GraphOutput)
				{
					return (InOutputNode.GetID() == GraphOutput.NodeID);
				};

				return InOwningGraph.Interface.Outputs.FindByPredicate(IsMatchingOutput);
			}
			return nullptr;
		}

		bool AddNodesToGraph(FBuildGraphContext& InGraphContext)
		{
			TSet<FNodeIDVertexID> GraphEdgeDestinations;
			const TArray<FMetasoundFrontendEdge>& GraphEdges = InGraphContext.PagedGraph.Edges;
			Algo::Transform(GraphEdges, GraphEdgeDestinations, [](const FMetasoundFrontendEdge& Edge) 
			{
				return FNodeIDVertexID{Edge.ToNodeID, Edge.ToVertexID};
			});

			for (const FMetasoundFrontendNode& Node : InGraphContext.PagedGraph.Nodes)
			{
				const FMetasoundFrontendClass* NodeClass = InGraphContext.BuildContext.FrontendClasses.FindRef(Node.ClassID);

				if (ensure(nullptr != NodeClass))
				{
					switch (NodeClass->Metadata.GetType())
					{
						case EMetasoundFrontendClassType::Input:
						{
							const FMetasoundFrontendClassInput* ClassInput = FindClassInputForInputNode(InGraphContext.GraphClass, Node);

							if (nullptr != ClassInput)
							{
								TSharedPtr<const INode> InputNode(CreateInputNode(InGraphContext.BuildContext, Node, *NodeClass, *ClassInput).Release());
								InGraphContext.Graph->AddInputNode(Node.GetID(), ClassInput->Name, InputNode);
							}
							else
							{
								const FString GraphClassIDString = InGraphContext.GraphClass.ID.ToString();
								UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to match input node [NodeID:%s, NodeName:%s] to owning graph [ClassID:%s] input."), *InGraphContext.BuildContext.DebugAssetName, *Node.GetID().ToString(), *Node.Name.ToString(), *GraphClassIDString);
								return false;
							}
						}
						break;

						case EMetasoundFrontendClassType::Output:
						{
							const FMetasoundFrontendClassOutput* ClassOutput = FindClassOutputForOutputNode(InGraphContext.GraphClass, Node);
							if (nullptr != ClassOutput)
							{
								TSharedPtr<const INode> OutputNode(CreateOutputNode(InGraphContext.BuildContext, Node, *NodeClass, InGraphContext, GraphEdgeDestinations).Release());
								InGraphContext.Graph->AddOutputNode(Node.GetID(), ClassOutput->Name, OutputNode);
							}
							else
							{
								const FString GraphClassIDString = InGraphContext.GraphClass.ID.ToString();
								UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to match output node [NodeID:%s, NodeName:%s] to owning graph [ClassID:%s] output."), *InGraphContext.BuildContext.DebugAssetName, *Node.GetID().ToString(), *Node.Name.ToString(), *GraphClassIDString);
								return false;
							}
						}
						break;

						case EMetasoundFrontendClassType::Graph:
						{
							const TSharedPtr<const INode> SubgraphPtr = InGraphContext.BuildContext.Graphs.FindRef(Node.ClassID);

							if (SubgraphPtr.IsValid())
							{
								InGraphContext.Graph->AddNode(Node.GetID(), SubgraphPtr);
							}
							else
							{
								UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to find subgraph for node [NodeID:%s, NodeName:%s, ClassID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Node.GetID().ToString(), *Node.Name.ToString(), *Node.ClassID.ToString());
								return false;
							}
						}
						break;

						case EMetasoundFrontendClassType::Literal:
						{
							checkNoEntry(); // Unsupported.
							return false;
						}

						case EMetasoundFrontendClassType::Variable:
						{
							TSharedPtr<const INode> VariableNode(CreateVariableNode(InGraphContext.BuildContext, Node, InGraphContext.PagedGraph).Release());
							InGraphContext.Graph->AddNode(Node.GetID(), VariableNode);
						}
						break;

						// Templates, variable accessors and mutators are
						// constructed with the same parameters as external nodes.
						case EMetasoundFrontendClassType::Template:
						case EMetasoundFrontendClassType::VariableAccessor:
						case EMetasoundFrontendClassType::VariableDeferredAccessor:
						case EMetasoundFrontendClassType::VariableMutator:
						case EMetasoundFrontendClassType::External:
						default:
						{
							TSharedPtr<const INode> ExternalNode(CreateExternalNode(InGraphContext.BuildContext, Node, *NodeClass, InGraphContext, GraphEdgeDestinations).Release());
							InGraphContext.Graph->AddNode(Node.GetID(), ExternalNode);
						}
						break;
					}
				}
			}

			return true;
		}

		bool AddEdgesToGraph(FBuildGraphContext& InGraphContext)
		{
			// Pair of frontend node and core node. The frontend node can be one of
			// several types.
			struct FCoreNodeAndFrontendVertex
			{
				const INode* Node = nullptr;
				const FMetasoundFrontendVertex* Vertex = nullptr;
			};

			TMap<FNodeIDVertexID, FCoreNodeAndFrontendVertex> NodeSourcesByID;
			TMap<FNodeIDVertexID, FCoreNodeAndFrontendVertex> NodeDestinationsByID;

			// Add nodes to NodeID/VertexID map
			for (const FMetasoundFrontendNode& Node : InGraphContext.PagedGraph.Nodes)
			{
				const INode* CoreNode = InGraphContext.Graph->FindNode(Node.GetID());
				if (nullptr == CoreNode)
				{
					UE_LOG(LogMetaSound, Warning, TEXT("Metasound '%s': Could not find referenced node [Name:%s, NodeID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Node.Name.ToString(), *Node.GetID().ToString());
					return false;
				}

				for (const FMetasoundFrontendVertex& Vertex : Node.Interface.Inputs)
				{
					NodeDestinationsByID.Add(FNodeIDVertexID(Node.GetID(), Vertex.VertexID), FCoreNodeAndFrontendVertex({CoreNode, &Vertex}));
				}

				for (const FMetasoundFrontendVertex& Vertex : Node.Interface.Outputs)
				{
					NodeSourcesByID.Add(FNodeIDVertexID(Node.GetID(), Vertex.VertexID), FCoreNodeAndFrontendVertex({CoreNode, &Vertex}));
				}
			};

			for (const FMetasoundFrontendEdge& Edge : InGraphContext.PagedGraph.Edges)
			{
				const FNodeIDVertexID DestinationKey(Edge.ToNodeID, Edge.ToVertexID);
				const FCoreNodeAndFrontendVertex* DestinationNodeAndVertex = NodeDestinationsByID.Find(DestinationKey);

				if (nullptr == DestinationNodeAndVertex)
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to add edge. Could not find destination [NodeID:%s, VertexID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Edge.ToNodeID.ToString(), *Edge.ToVertexID.ToString());
					return false;
				}

				if (nullptr == DestinationNodeAndVertex->Node)
				{
					UE_LOG(LogMetaSound, Warning, TEXT("MetaSound '%s': 'Failed to add edge. Null destination node [NodeID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Edge.ToNodeID.ToString());
					return false;
				}

				const FNodeIDVertexID SourceKey(Edge.FromNodeID, Edge.FromVertexID);
				const FCoreNodeAndFrontendVertex* SourceNodeAndVertex = NodeSourcesByID.Find(SourceKey);

				if (nullptr == SourceNodeAndVertex)
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to add edge. Could not find source [NodeID:%s, VertexID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Edge.FromNodeID.ToString(), *Edge.FromVertexID.ToString());
					return false;
				}

				if (nullptr == SourceNodeAndVertex->Node)
				{
					UE_LOG(LogMetaSound, Warning, TEXT("MetaSound '%s': Skipping edge. Null source node [NodeID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Edge.FromNodeID.ToString());
					return false;
				}

				const INode* FromNode = SourceNodeAndVertex->Node;
				const FVertexName FromVertexKey = SourceNodeAndVertex->Vertex->Name;

				const INode* ToNode = DestinationNodeAndVertex->Node;
				const FVertexName ToVertexKey = DestinationNodeAndVertex->Vertex->Name;

				bool bSuccess = InGraphContext.Graph->AddDataEdge(*FromNode, FromVertexKey,  *ToNode, ToVertexKey);

				// If succeeded, remove input as viable vertex to construct default variable, as it has been superceded by a connection.
				if (bSuccess)
				{
					FNodeIDVertexID DestinationPair { ToNode->GetInstanceID(), DestinationNodeAndVertex->Vertex->VertexID };
					InGraphContext.DefaultInputs.Remove(DestinationPair);
				}
				else
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to connect edge from [NodeID:%s, VertexID:%s] to [NodeID:%s, VertexID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *Edge.FromNodeID.ToString(), *Edge.FromVertexID.ToString(), *Edge.ToNodeID.ToString(), *Edge.ToVertexID.ToString());
					return false;
				}
			}

			return true;
		}

		bool AddDefaultInputLiterals(FBuildGraphContext& InGraphContext)
		{
			using namespace Metasound::Frontend;
			using namespace LiteralNodeNames; 

			using FIterator = FDefaultInputByIDMap::TIterator;

			for (FDefaultInputByIDMap::ElementType& Pair : InGraphContext.DefaultInputs)
			{
				FDefaultLiteralData& LiteralData = Pair.Value;
				const FGuid LiteralNodeID = Frontend::CreateLocallyUniqueId();

				// 1. Construct and add the default variable to the graph
				{
					TUniquePtr<const INode> DefaultLiteral = IDataTypeRegistry::Get().CreateLiteralNode(LiteralData.TypeName, MoveTemp(LiteralData.InitParams));
					InGraphContext.Graph->AddNode(LiteralNodeID, TSharedPtr<const INode>(DefaultLiteral.Release()));
				}

				// 2. Connect the default variable to the expected input
				const INode* FromNode = InGraphContext.Graph->FindNode(LiteralNodeID);
				if (nullptr == FromNode)
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to find node in graph [NodeID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *LiteralNodeID.ToString());
					return false;
				}
				const FVertexName& FromVertexName = METASOUND_GET_PARAM_NAME(OutputValue);

				const INode* ToNode = InGraphContext.Graph->FindNode(LiteralData.DestinationNodeID);
				if (nullptr == ToNode)
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to node in graph [NodeID:%s]"), *InGraphContext.BuildContext.DebugAssetName, *LiteralData.DestinationNodeID.ToString());
					return false;
				}
				const FVertexName& ToVertexName = LiteralData.DestinationVertexKey;

				bool bSuccess = InGraphContext.Graph->AddDataEdge(*FromNode, FromVertexName, *ToNode, ToVertexName);
				if (!bSuccess)
				{
					UE_LOG(LogMetaSound, Error, TEXT("MetaSound '%s': Failed to connect default variable edge: from '%s' to '%s'"), *InGraphContext.BuildContext.DebugAssetName, *FromVertexName.ToString(), *ToVertexName.ToString());
					return false;
				}
			}

			// Clear default inputs because literals have been moved out of default input map.
			InGraphContext.DefaultInputs.Reset();
			return true;
		}


		bool SortSubgraphDependencies(TArray<const FMetasoundFrontendGraphClass*>& Subgraphs)
		{
			// Helper for caching and querying subgraph dependencies
			struct FSubgraphDependencyLookup
			{
				FSubgraphDependencyLookup(TArrayView<const FMetasoundFrontendGraphClass*> InGraphs)
				{
					// Map ClassID to graph pointer. 
					TMap<FGuid, const FMetasoundFrontendGraphClass*> ClassIDAndGraph;
					for (const FMetasoundFrontendGraphClass* Graph: InGraphs)
					{
						ClassIDAndGraph.Add(Graph->ID, Graph);
					}

					// Cache subgraph dependencies.
					for (const FMetasoundFrontendGraphClass* GraphClass : InGraphs)
					{
						for (const FMetasoundFrontendNode& Node : GraphClass->GetConstDefaultGraph().Nodes)
						{
							if (ClassIDAndGraph.Contains(Node.ClassID))
							{
								DependencyMap.Add(GraphClass, ClassIDAndGraph[Node.ClassID]);
							}
						}
					}
				}

				TArray<const FMetasoundFrontendGraphClass*> operator()(const FMetasoundFrontendGraphClass* InParent) const
				{
					TArray<const FMetasoundFrontendGraphClass*> Dependencies;
					DependencyMap.MultiFind(InParent, Dependencies);
					return Dependencies;
				}

			private:

				TMultiMap<const FMetasoundFrontendGraphClass*, const FMetasoundFrontendGraphClass*> DependencyMap;
			};

			bool bSuccess = Algo::TopologicalSort(Subgraphs, FSubgraphDependencyLookup(Subgraphs));
			if (!bSuccess)
			{
				UE_LOG(LogMetaSound, Error, TEXT("Failed to topologically sort subgraphs. Possible recursive subgraph dependency"));
			}

			return bSuccess;
		}

		TUniquePtr<FFrontendGraph> CreateGraphInternal(FBuildContext& InContext, const FMetasoundFrontendGraphClass& InGraphClass)
		{
			const FString GraphName = InContext.DebugAssetName;

			const FGuid PageID = GraphBuilderPrivate::ResolveTargetPageID(InGraphClass);
			const FMetasoundFrontendGraph& PageGraph = InGraphClass.FindConstGraphChecked(PageID);
			FBuildGraphContext BuildGraphContext
			{
				MakeUnique<FFrontendGraph>(GraphName, InContext.GraphId),
				InGraphClass,
				PageGraph,
				InContext
			};

			bool bSuccess = AddNodesToGraph(BuildGraphContext);

			if (bSuccess)
			{
				bSuccess = AddEdgesToGraph(BuildGraphContext);
			}

			if (bSuccess)
			{
				bSuccess = AddDefaultInputLiterals(BuildGraphContext);
			}

			if (bSuccess)
			{
				return MoveTemp(BuildGraphContext.Graph);
			}
			else
			{
				return TUniquePtr<FFrontendGraph>(nullptr);
			}
		}
	} // namespace GraphBuilderPrivate

	/** Check that all dependencies are C++ class dependencies. */
	bool FGraphBuilder::IsFlat(const FMetasoundFrontendDocument& InDocument)
	{
		if (InDocument.Subgraphs.Num() > 0)
		{
			return false;
		}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return IsFlat(InDocument.RootGraph, InDocument.Dependencies);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	bool FGraphBuilder::IsFlat(const FMetasoundFrontendGraphClass& InRoot, const TArray<FMetasoundFrontendClass>& InDependencies)
	{
		// All dependencies are external dependencies in a flat graph
		auto IsClassExternal = [&](const FMetasoundFrontendClass& InDesc) 
		{
			const bool bIsExternal = (InDesc.Metadata.GetType() == EMetasoundFrontendClassType::External) ||
				(InDesc.Metadata.GetType() == EMetasoundFrontendClassType::Template) ||
				(InDesc.Metadata.GetType() == EMetasoundFrontendClassType::Input) ||
				(InDesc.Metadata.GetType() == EMetasoundFrontendClassType::Output);
			return bIsExternal;
		};
		const bool bIsEveryDependencyExternal = Algo::AllOf(InDependencies, IsClassExternal);

		if (!bIsEveryDependencyExternal)
		{
			return false;
		}

		// All the dependencies are met 
		TSet<FGuid> AvailableDependencies;
		Algo::Transform(InDependencies, AvailableDependencies, [](const FMetasoundFrontendClass& InDesc) { return InDesc.ID; });

		auto IsDependencyMet = [&](const FMetasoundFrontendNode& InNode) 
		{ 
			return AvailableDependencies.Contains(InNode.ClassID);
		};

		const bool bIsEveryDependencyMet = Algo::AllOf(InRoot.GetConstDefaultGraph().Nodes, IsDependencyMet);

		return bIsEveryDependencyMet;
	}


	TUniquePtr<FFrontendGraph> FGraphBuilder::CreateGraph(const FMetasoundFrontendGraphClass& InGraph, const TArray<FMetasoundFrontendGraphClass>& InSubgraphs, const TArray<FMetasoundFrontendClass>& InDependencies, const Frontend::FProxyDataCache& InProxyDataCache, const FString& InDebugAssetName, const FGuid InGraphId)
	{
		using namespace GraphBuilderPrivate;

		FBuildContext Context
		{
			InDebugAssetName, 					// DebugAssetName
			{}, 								// FrontendClasses
			{}, 								// Graphs
			Frontend::IDataTypeRegistry::Get(), // DataTypeRegistry
			InProxyDataCache, 					// ProxyDataCache
			InGraphId							// GraphId
		};

		// Gather all references to node classes from external dependencies and subgraphs.
		for (const FMetasoundFrontendClass& ExtClass : InDependencies)
		{
			Context.FrontendClasses.Add(ExtClass.ID, &ExtClass);
		}
		for (const FMetasoundFrontendClass& ExtClass : InSubgraphs)
		{
			Context.FrontendClasses.Add(ExtClass.ID, &ExtClass);
		}

		// Sort subgraphs so that dependent subgraphs are created in correct order.
		TArray<const FMetasoundFrontendGraphClass*> FrontendSubgraphPtrs;
		Algo::Transform(InSubgraphs, FrontendSubgraphPtrs, [](const FMetasoundFrontendGraphClass& InClass) { return &InClass; });

		bool bSuccess = SortSubgraphDependencies(FrontendSubgraphPtrs);
		if (!bSuccess)
		{
			UE_LOG(LogMetaSound, Error, TEXT("Failed to create graph due to failed subgraph ordering in asset '%s'."), *InDebugAssetName);
			return TUniquePtr<FFrontendGraph>(nullptr);
		}

		// Create each subgraph.
		for (const FMetasoundFrontendGraphClass* FrontendSubgraphPtr : FrontendSubgraphPtrs)
		{
			TSharedPtr<const INode> Subgraph(CreateGraphInternal(Context, *FrontendSubgraphPtr).Release());
			if (!Subgraph.IsValid())
			{
				UE_LOG(LogMetaSound, Warning, TEXT("Failed to create subgraph [SubgraphName: %s] in asset '%s'"), *FrontendSubgraphPtr->Metadata.GetClassName().ToString(), *InDebugAssetName);
			}
			else
			{
				// Add subgraphs to context so they are accessible for subsequent graphs.
				Context.Graphs.Add(FrontendSubgraphPtr->ID, Subgraph);
			}
		}

		// Create parent graph.
		return CreateGraphInternal(Context, InGraph);
	}

	TUniquePtr<FFrontendGraph> FGraphBuilder::CreateGraph(const FMetasoundFrontendDocument& InDocument, const FString& InDebugAssetName)
	{
		// Create proxies before creating graph.
		Frontend::FProxyDataCache ProxyDataCache;
		ProxyDataCache.CreateAndCacheProxies(InDocument);
		
		return CreateGraph(InDocument, ProxyDataCache, InDebugAssetName, Frontend::CreateLocallyUniqueId());
	}

	TUniquePtr<FFrontendGraph> FGraphBuilder::CreateGraph(const FMetasoundFrontendGraphClass& InGraph, const TArray<FMetasoundFrontendGraphClass>& InSubgraphs, const TArray<FMetasoundFrontendClass>& InDependencies, const FString& InDebugAssetName)
	{
		// Create proxies before building graph
		Frontend::FProxyDataCache ProxyDataCache;
		ProxyDataCache.CreateAndCacheProxies(InGraph);

		for (const FMetasoundFrontendGraphClass& SubgraphClass : InSubgraphs)
		{
			ProxyDataCache.CreateAndCacheProxies(SubgraphClass);
		}

		for (const FMetasoundFrontendClass& DependencyClass : InDependencies)
		{
			ProxyDataCache.CreateAndCacheProxies(DependencyClass);
		}

		return CreateGraph(InGraph, InSubgraphs, InDependencies, ProxyDataCache, InDebugAssetName, Frontend::CreateLocallyUniqueId());
	}

	TUniquePtr<FFrontendGraph> FGraphBuilder::CreateGraph(const FMetasoundFrontendDocument& InDocument, const Frontend::FProxyDataCache& InProxyDataCache, const FString& InDebugAssetName, const FGuid InGraphId)
	{
		return CreateGraph(InDocument.RootGraph, InDocument.Subgraphs, InDocument.Dependencies, InProxyDataCache, InDebugAssetName, InGraphId);
	}
}

