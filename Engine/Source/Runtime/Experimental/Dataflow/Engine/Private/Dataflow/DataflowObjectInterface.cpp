// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowCompiler.h"
#include "Dataflow/DataflowInstance.h"

namespace UE::Dataflow
{
	template class TEngineContext<FContextSingle>;
	template class TEngineContext<FContextThreaded>;

	namespace Private
	{
		bool EvaluateGraphInternal(TSharedRef<IDataflowEvaluator> Evaluator, UObject* Owner, FOnPostEvaluationFunction OnPostEvaluation)
		{
			if (UDataflow* DataflowObject = InstanceUtils::GetDataflowAssetFromObject(Owner))
			{
				if (TSharedPtr<FGraph> Graph = DataflowObject->GetDataflow())
				{
					UE::Dataflow::FCompilerParameters Params;
					Params.DataflowObjectToCompile = DataflowObject;

					UE::Dataflow::FCompilerResults Results;
					if (UE::Dataflow::FCompiler::Compile(Params, Results))
					{
						if (TSharedPtr<const UE::Dataflow::FCompiledGraph> CompiledGraph = Results.GetCompiledGraph(DataflowObject))
						{
							Evaluator->Start(Graph.ToSharedRef(), CompiledGraph.ToSharedRef(), FGuid(), OnPostEvaluation);
							return true;
						}
					}
				}
			}
			return false;
		}

		void UpdateAssetFromTerminalNodes(FContext& Context, UObject* Asset, bool bUseAllTerminals)
		{
			if (UDataflow* DataflowObject = InstanceUtils::GetDataflowAssetFromObject(Asset))
			{
				if (TSharedPtr<FGraph> Graph = DataflowObject->GetDataflow())
				{
					TArray<TSharedPtr<FDataflowNode>> TerminalNodes;
					if (bUseAllTerminals)
					{
						TerminalNodes = Graph->GetFilteredNodes(FDataflowTerminalNode::StaticType());
					}
					else
					{
						const FName TerminalNodeName = InstanceUtils::GetTerminalNodeNameFromObject(Asset);
						if (const TSharedPtr<FDataflowNode> TerminalNode = Graph->FindFilteredNode(FDataflowTerminalNode::StaticType(), TerminalNodeName))
						{
							TerminalNodes.Add(TerminalNode);
						}
					}

					for (TSharedPtr<FDataflowNode> Node : TerminalNodes)
					{
						if (const FDataflowTerminalNode* TerminalNode = Node ? Node->AsType<const FDataflowTerminalNode>() : nullptr)
						{
							// Note: If the node is deactivated and has any outputs, then these outputs might still need to be forwarded.
							//       Therefore the Evaluate method has to be called for whichever value of bActive.
							//       This however isn't the case of SetAssetValue() for which the active state needs to be checked before the call.
							if (TerminalNode->IsActive() && Asset)
							{
								TerminalNode->SetAssetValue(Asset, Context);
							}
						}
					}
				}
			}
		}
	}
}
