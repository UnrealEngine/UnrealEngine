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
		void UpdateAssetFromNode(FContext& Context, const FDataflowNode& Node, UObject* Asset)
		{
			if (const FDataflowTerminalNode* TerminalNode = Node.AsType<const FDataflowTerminalNode>())
			{
				// Note: If the node is deactivated and has any outputs, then these outputs might still need to be forwarded.
				//       Therefore the Evaluate method has to be called for whichever value of bActive.
				//       This however isn't the case of SetAssetValue() for which the active state needs to be checked before the call.
				if (TerminalNode->IsActive())
				{
					TerminalNode->SetAssetValue(Asset, Context);
				}
			}
		}

		bool EvaluateGraphInternal(TSharedRef<IDataflowEvaluator> Evaluator, UObject* Owner, FOnPostEvaluationFunction OnPostEvaluation)
		{
			if (UDataflow* DataflowObject = InstanceUtils::GetDataflowAssetFromObject(Owner))
			{
				if (TSharedPtr<FGraph> Graph = DataflowObject->GetDataflow())
				{
					if (TSharedPtr<const UE::Dataflow::FCompiledGraph> CompiledGraph = DataflowObject->CompileGraphIfNeeded())
					{
						TWeakObjectPtr<UObject> WeakOwner = Owner;

						FDataflowEvaluatorParameters Params(CompiledGraph.ToSharedRef());
						Params.OnPostEvaluation = OnPostEvaluation;
						Params.OnTerminalNodeEvaluated = [WeakOwner](FContext& Context, const FDataflowNode& Node)
							{
								if (TStrongObjectPtr<UObject> Owner = WeakOwner.Pin())
								{
									UpdateAssetFromNode(Context, Node, Owner.Get());
								}
							};
						Evaluator->Start(Params);
						return true;
					}
				}
			}
			return false;
		}
	}
}
