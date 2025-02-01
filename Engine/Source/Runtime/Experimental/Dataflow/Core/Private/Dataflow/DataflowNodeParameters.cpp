// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowNodeParameters.h"

#include "Dataflow/DataflowArchive.h"
#include "Dataflow/DataflowContextCachingFactory.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowNode.h"
#include "Serialization/Archive.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "IMessageLogListing.h"
#include "MessageLogModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/UObjectToken.h"
#include "Dataflow/DataflowPath.h"

namespace UE::Dataflow
{
	uint64 FTimestamp::Invalid = 0;
	uint64 FTimestamp::Current() { return FPlatformTime::Cycles64(); }

	FTimestamp FContext::GetTimestamp(FContextCacheKey Key) const
	{
		if (const TUniquePtr<FContextCacheElementBase>* const Cache = const_cast<FContext*>(this)->GetDataImpl(Key))
		{
			return (*Cache)->GetTimestamp();
		}
		return FTimestamp::Invalid;
	}

	void FContext::PushToCallstack(const FDataflowConnection* Connection)
	{
#if DATAFLOW_EDITOR_EVALUATION
		Callstack.Push(Connection);
#endif
	}

	void FContext::PopFromCallstack(const FDataflowConnection* Connection)
	{
#if DATAFLOW_EDITOR_EVALUATION
		ensure(Connection == Callstack.Top());
		Callstack.Pop();
#endif
	}

	bool FContext::IsInCallstack(const FDataflowConnection* Connection) const
	{
#if DATAFLOW_EDITOR_EVALUATION
		return Callstack.Contains(Connection);
#else
		return false;
#endif
	}

	bool FContext::IsCacheEntryAfterTimestamp(FContextCacheKey InKey, const FTimestamp InTimestamp) const
	{
		if (HasData(InKey))
		{
			if (const TUniquePtr<FContextCacheElementBase>* const CacheEntry = GetDataImpl(InKey))
			{
				if (*CacheEntry)
				{
					if ((*CacheEntry)->GetTimestamp() >= InTimestamp)
					{
						return true;
					}
				}
			}
		}

		return false;
	}

	void FContext::Info(const FString& InInfo, const FDataflowNode* InNode, const FDataflowOutput* InOutput)
	{
		if (OnContextHasInfo.IsBound())
		{
			OnContextHasInfo.Broadcast(InNode, InOutput, InInfo);
		}

		NodesWithInfo.Add(InNode);
	}

	int32 FContext::GetNumInfo() const
	{
		return NodesWithInfo.Num();
	}

	void FContext::Warning(const FString& InWarning, const FDataflowNode* InNode, const FDataflowOutput* InOutput)
	{
		if (OnContextHasWarning.IsBound())
		{
			OnContextHasWarning.Broadcast(InNode, InOutput, InWarning);
		}

		NodesWithWarning.Add(InNode);
	}

	int32 FContext::GetNumWarnings() const
	{
		return NodesWithWarning.Num();
	}

	void FContext::Error(const FString& InError, const FDataflowNode* InNode, const FDataflowOutput* InOutput)
	{
		if (OnContextHasError.IsBound())
		{
			OnContextHasError.Broadcast(InNode, InOutput, InError);
		}
	
		NodesWithError.Add(InNode);

		//
		// Add all the connected nodes to NodesFailed set
		//
#if DATAFLOW_EDITOR_EVALUATION
		const int32 NumNodesInCallStack = Callstack.Num();
		if (NumNodesInCallStack > 1)
		{
			for (int32 Idx = NumNodesInCallStack - 2; Idx >= 0; --Idx)
			{
				const FDataflowNode* OwningNode = Callstack[Idx]->GetOwningNode();
				const FString WarningStr = FString(TEXT("Evaluation failed"));

				if (OnContextHasError.IsBound())
				{
					OnContextHasWarning.Broadcast(OwningNode, InOutput, WarningStr);
				}

				NodesFailed.Add(OwningNode);
			}
		}
#endif
	}

	int32 FContext::GetNumErrors() const
	{
		return NodesWithError.Num();
	}

	void FContext::ClearNodesData()
	{
		NodesWithInfo.Empty();
		NodesWithWarning.Empty();
		NodesWithError.Empty();
		NodesFailed.Empty();
	}

	FContextScopedCallstack::FContextScopedCallstack(FContext& InContext, const FDataflowConnection* InConnection)
		: Context(InContext)
		, Connection(InConnection)
	{
		bLoopDetected = Context.IsInCallstack(Connection);
		Context.PushToCallstack(Connection);
	}

	FContextScopedCallstack::~FContextScopedCallstack()
	{
		Context.PopFromCallstack(Connection);
	}

	void FContext::BeginContextEvaluation(const FDataflowNode * Node, const FDataflowOutput * Output)
	{
		if (Output)
		{
			Evaluate(*Output);
		}
		else if (Node)
		{
			if (Node->NumOutputs())
			{
				for (const FDataflowOutput* const NodeOutput : Node->GetOutputs())
				{
					Evaluate(*NodeOutput);
				}
			}
			// Note: If the node is deactivated and has an output (like above), then the output might still need to be forwarded.
			//       Therefore the Evaluate method has to be called for whichever value of bActive.
			//       However if the node is deactivated and has no outputs (like below), now is the time to check its bActive state.
			else if (Node->IsActive() && !Node->IsFrozen())
			{
				// TODO: When no outputs are specified, this call to Evaluate should really be removed.
				//       The purpose of the node evaluation function is to evaluate outputs.
				//       Therefore if a node has no outputs, then it shouldn't need any evaluation.

				if (this->OnNodeBeginEvaluateMulticast.IsBound())
				{
					this->OnNodeBeginEvaluateMulticast.Broadcast(Node, Output);
				}

				UE_LOG(LogChaosDataflow, Verbose, TEXT("FDataflowNode::Evaluate(): Node [%s], Output [nullptr], NodeTimestamp [%lu]"), *Node->GetName().ToString(), Node->GetTimestamp().Value);
				Node->Evaluate(*this, nullptr);

				if (this->OnNodeFinishEvaluateMulticast.IsBound())
				{
					this->OnNodeFinishEvaluateMulticast.Broadcast(Node, Output);
				}
			}
		}
		else
		{
			ensureMsgf(false, TEXT("Invalid arguments, either Node or Output needs to be non null."));
		}
	}

	void FContextSingle::Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output)
	{
		BeginContextEvaluation(Node, Output);
	}

	bool FContextSingle::Evaluate(const FDataflowOutput& Connection)
	{
#if WITH_EDITOR
		//
		// Check if all DataflowIntrinsic input(s) connected
		// 
		const FDataflowNode* Node = Connection.GetOwningNode();
		TArray<FDataflowInput*> Inputs = Node->GetInputs();
		for (FDataflowInput* Input : Inputs)
		{
			if (Input->IsRequired() && Input->GetConnection() == nullptr)
			{
				const FString InputNameStr = Input->GetName().ToString();
				const FString WarningMsg = FString::Printf(TEXT("Missing connection to required input : %s"), *InputNameStr);
				this->Warning(WarningMsg, Node);
			}
		}

		UE_LOG(LogChaosDataflow, VeryVerbose, TEXT("FContextSingle::Evaluate(): Node [%s], Output [%s]"), *Connection.GetOwningNode()->GetName().ToString(), *Connection.GetName().ToString());
#endif // EDITOR_ONLY

		if (OnNodeBeginEvaluateMulticast.IsBound())
		{
			this->OnNodeBeginEvaluateMulticast.Broadcast(Connection.GetOwningNode(), &Connection);
		}

		const bool RetValue = Connection.EvaluateImpl(*this);

		if (OnNodeFinishEvaluateMulticast.IsBound())
		{
			this->OnNodeFinishEvaluateMulticast.Broadcast(Connection.GetOwningNode(), &Connection);
		}

		return !GetNumErrors() && RetValue;
	}

	void FContextThreaded::Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output)
	{
		BeginContextEvaluation(Node, Output);
	}

	bool FContextThreaded::Evaluate(const FDataflowOutput& Connection)
	{
		UE_LOG(LogChaosDataflow, VeryVerbose, TEXT("FContextThreaded::Evaluate(): Node [%s], Output [%s]"), *Connection.GetOwningNode()->GetName().ToString(), *Connection.GetName().ToString());
		Connection.OutputLock->Lock(); ON_SCOPE_EXIT{ Connection.OutputLock->Unlock(); };
		return Connection.EvaluateImpl(*this);
	}

	void FContextCache::Serialize(FArchive& Ar)
	{
		if (Ar.IsSaving())
		{

			const int64 NumElementsSavedPosition = Ar.Tell();
			int64 NumElementsWritten = 0;
			Ar << NumElementsWritten;

			for (TPair<FContextCacheKey, TUniquePtr<FContextCacheElementBase>>& Elem : Pairs)
			{
				// note : we only serialize typed cache element and ignore the reference ones ( since they don't hold data per say )
				// Also UObject pointers aren't serialized, as there are no ways to differentiate the objects owned by the cache 
				// from the ones own by any other owners for now.
				if (Elem.Value && Elem.Value->Property && Elem.Value->Type == FContextCacheElementBase::EType::CacheElementTyped)
				{
					FProperty* Property = (FProperty*)Elem.Value->Property;
					FName TypeName = FDataflowConnection::GetTypeNameFromProperty(Property);
					FGuid NodeGuid = Elem.Value->NodeGuid;
					uint32 NodeHash = Elem.Value->NodeHash;

					if (FContextCachingFactory::GetInstance()->Contains(TypeName))
					{
						Ar << TypeName << Elem.Key << NodeGuid << NodeHash << Elem.Value->Timestamp;

						DATAFLOW_OPTIONAL_BLOCK_WRITE_BEGIN()
						{
							FContextCachingFactory::GetInstance()->Serialize(Ar, {TypeName, NodeGuid, Elem.Value.Get(), NodeHash, Elem.Value->Timestamp});
						}
						DATAFLOW_OPTIONAL_BLOCK_WRITE_END();

						NumElementsWritten++;
					}
				}
			}


			if (NumElementsWritten)
			{
				const int64 FinalPosition = Ar.Tell();
				Ar.Seek(NumElementsSavedPosition);
				Ar << NumElementsWritten;
				Ar.Seek(FinalPosition);
			}
		}
		else if (Ar.IsLoading())
		{
			int64 NumElementsWritten = 0;
			Ar << NumElementsWritten;
			for (int i = NumElementsWritten; i > 0; i--)
			{
				FName TypeName;
				FGuid NodeGuid;
				uint32 NodeHash;
				FContextCacheKey InKey;
				FTimestamp Timestamp = FTimestamp::Invalid;

				Ar << TypeName << InKey << NodeGuid << NodeHash << Timestamp;

				DATAFLOW_OPTIONAL_BLOCK_READ_BEGIN(FContextCachingFactory::GetInstance()->Contains(TypeName))
				{
					FContextCacheElementBase* NewElement = FContextCachingFactory::GetInstance()->Serialize(Ar, { TypeName, NodeGuid, nullptr, NodeHash, Timestamp });
					check(NewElement);
					NewElement->NodeGuid = NodeGuid;
					NewElement->NodeHash = NodeHash;
					NewElement->Timestamp = Timestamp;
					this->Add(InKey, TUniquePtr<FContextCacheElementBase>(NewElement));
				}
				DATAFLOW_OPTIONAL_BLOCK_READ_ELSE()
				{
				}
				DATAFLOW_OPTIONAL_BLOCK_READ_END();
			}
		}
	}
};

