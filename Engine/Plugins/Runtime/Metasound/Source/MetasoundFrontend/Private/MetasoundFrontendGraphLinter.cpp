// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundFrontendGraphLinter.h"

#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendGraphController.h"


namespace Metasound
{
	namespace Frontend
	{
		bool FGraphLinter::DoesConnectionCauseLoop(const IInputController& InInputController, const IOutputController& InOutputController)
		{
			bool bCausesLoop = false;

			FConstNodeHandle OutputNode = InOutputController.GetOwningNode();
			FConstNodeHandle InputNode = InInputController.GetOwningNode();

			const FGuid InputNodeID = InputNode->GetID();
			const FGuid OutputNodeID = OutputNode->GetID();
			const FGuid InputVertexID = InInputController.GetID();

PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// Sets bCausesLoop if the input node already has a path to the output node
			FGraphLinter::DepthFirstTraversal(*InputNode, [&](const INodeController& Node) -> TSet<FGuid>
			{
				TSet<FGuid> Children;

				if (OutputNodeID == Node.GetID())
				{
					// If the input node can already reach the output node, then this 
					// connection will cause a loop.
					bCausesLoop = true;
				}

				if (!bCausesLoop)
				{
					// Only produce children if no loop exists to avoid wasting unnecessary CPU
					if (Node.IsValid())
					{
						TArray<FConstOutputHandle> NodeOutputs = Node.GetConstOutputs();
						for (const FConstOutputHandle& Output : NodeOutputs)
						{
							TArray<FConstInputHandle> ConnectedInputs = Output->GetConstConnectedInputs();
							for (const FConstInputHandle& Input : ConnectedInputs)
							{
								Children.Add(Input->GetOwningNode()->GetID());
							}
						}
							
					}
				}

				return Children;
			});
PRAGMA_ENABLE_DEPRECATION_WARNINGS

			return bCausesLoop;
		}


		bool FGraphLinter::IsReachableDownstream(const INodeController& InFromNode, const INodeController& InToNode)
		{
			bool bIsReachable = false;
			const FGuid ToNodeID = InToNode.GetID();


PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// Sets bCausesLoop if the FromNode has a path to the ToNode
			FGraphLinter::DepthFirstTraversal(InFromNode, [&](const INodeController& Node) -> TSet<FGuid>
			{
				TSet<FGuid> Children;

				if (ToNodeID == Node.GetID())
				{
					bIsReachable = true;
				}

				if (!bIsReachable)
				{
					// Only produce children if bIsReachbable is not set to avoid wasting CPU. 
					if (Node.IsValid())
					{
						TArray<FConstOutputHandle> NodeOutputs = Node.GetConstOutputs();
						for (const FConstOutputHandle& Output : NodeOutputs)
						{
							TArray<FConstInputHandle> ConnectedInputs = Output->GetConstConnectedInputs();
							for (const FConstInputHandle& Input : ConnectedInputs)
							{
								Children.Add(Input->GetOwningNode()->GetID());
							}
						}
						
					}
				}

				return Children;
			});
PRAGMA_ENABLE_DEPRECATION_WARNINGS

			return bIsReachable;
		}

		bool FGraphLinter::IsReachableUpstream(const INodeController& InFromNode, const INodeController& InToNode)
		{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// Searching upstream is equivalent to swapping the order of the nodes 
			// and searching downstream.
			return IsReachableDownstream(InToNode, InFromNode);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		void FGraphLinter::DepthFirstTraversal(const INodeController& Node, FDepthFirstVisitFunction Visit)
		{
			// Non recursive depth first traversal.
			TArray<FGuid> Stack({Node.GetID()});
			TSet<FGuid> Visited;
			FConstGraphHandle Graph = Node.GetOwningGraph();

			while (Stack.Num() > 0)
			{
				FGuid CurrentNodeID = Stack.Pop();
				if (Visited.Contains(CurrentNodeID))
				{
					// Do not revisit a node that has already been visited. 
					continue;
				}

				FConstNodeHandle CurrentNode = Graph->GetNodeWithID(CurrentNodeID);

				TArray<FGuid> Children = Visit(*CurrentNode).Array();
				Stack.Append(Children);

				Visited.Add(CurrentNodeID);
			}
		}

		bool FGraphLinter::IsReachableDownstream(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, const FGuid& InToNodeID, const FGuid* InPageID)
		{
			bool bIsReachable = false;

			// Non recursive depth first traversal forward from the FromNode. The start
			// node is visited and compared, so a FromNode == ToNode query returns true.
			TArray<FGuid> Stack({ InFromNodeID });
			TSet<FGuid> Visited;

			while (Stack.Num() > 0)
			{
				const FGuid CurrentNodeID = Stack.Pop();
				if (Visited.Contains(CurrentNodeID))
				{
					// Do not revisit a node that has already been visited.
					continue;
				}

				if (InToNodeID == CurrentNodeID)
				{
					bIsReachable = true;
				}

				if (!bIsReachable)
				{
					// Only produce children if the target has not been reached to avoid
					// wasting unnecessary CPU. Children of a node are the owning nodes of
					// every input connected to that node's outputs (forward direction).
					const TArray<const FMetasoundFrontendVertex*> NodeOutputs = InBuilder.FindNodeOutputs(CurrentNodeID, FName(), InPageID);
					for (const FMetasoundFrontendVertex* Output : NodeOutputs)
					{
						if (Output)
						{
							TArray<const FMetasoundFrontendNode*> ConnectedNodes;
							InBuilder.FindNodeInputsConnectedToNodeOutput(CurrentNodeID, Output->VertexID, &ConnectedNodes, InPageID);
							for (const FMetasoundFrontendNode* ConnectedNode : ConnectedNodes)
							{
								if (ConnectedNode)
								{
									Stack.Add(ConnectedNode->GetID());
								}
							}
						}
					}
				}

				Visited.Add(CurrentNodeID);
			}

			return bIsReachable;
		}

		bool FGraphLinter::IsReachableUpstream(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, const FGuid& InToNodeID, const FGuid* InPageID)
		{
			// Searching upstream is equivalent to swapping the order of the nodes and
			// searching downstream.
			return IsReachableDownstream(InBuilder, InToNodeID, InFromNodeID, InPageID);
		}

		bool FGraphLinter::DoesConnectionCauseLoop(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InOutputNodeID, const FGuid& InInputNodeID, const FGuid* InPageID)
		{
			// The connection causes a loop if the input node already has a forward path
			// to the output node.
			return IsReachableDownstream(InBuilder, InInputNodeID, InOutputNodeID, InPageID);
		}
	}
}


