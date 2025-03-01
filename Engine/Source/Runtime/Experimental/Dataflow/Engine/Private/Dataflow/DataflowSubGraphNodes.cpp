// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowSubGraphNodes.h"

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSubGraph.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "GraphEditAction.h"

namespace UE::Dataflow::SubGraphNodes::Private
{
	class FContextSubGraph: public FContext
	{
	public:
		DATAFLOW_CONTEXT_INTERNAL(FContext, FContextSubGraph);

		FContextSubGraph(FContext& InParentContext, const ISubGraphContextCallback& InSubGraphCallback)
			: ParentContext(InParentContext)
			, SubGraphCallback(InSubGraphCallback)
		{}

		virtual void SetDataImpl(FContextCacheKey Key, TUniquePtr<FContextCacheElementBase>&& DataStoreEntry) override
		{
			DataStore.Emplace(Key, MoveTemp(DataStoreEntry));
		}

		virtual const TUniquePtr<FContextCacheElementBase>* GetDataImpl(FContextCacheKey Key) const override
		{
			return DataStore.Find(Key);
		}

		virtual bool HasDataImpl(FContextCacheKey Key, FTimestamp InTimestamp = FTimestamp::Invalid) const override
		{
			return DataStore.Contains(Key) && DataStore[Key]->GetTimestamp() >= InTimestamp;
		}

		virtual bool IsEmptyImpl() const override
		{
			return DataStore.IsEmpty();
		}

		virtual void Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output) override
		{
			BeginContextEvaluation(Node, Output);
		}

		virtual bool Evaluate(const FDataflowOutput& Connection) override
		{
			return Connection.EvaluateImpl(*this);
		}

		bool EvaluateSubGraph(const FDataflowSubGraphOutputNode& SubGraphOutputNode, const FDataflowNode& CallerNode, const FDataflowOutput& CallerOutput)
		{
			auto OnInfo = [this](const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Info)
				{
					ParentContext.Info(Info, Node, Output);
				};

			bool bHasWarning = false;
			auto OnWarning = [this, &bHasWarning](const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Warning)
				{
					ParentContext.Warning(Warning, Node, Output);
					bHasWarning = true;
				};

			bool bHasError = false;
			auto OnError = [this, &bHasError](const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Error)
				{
					ParentContext.Error(Error, Node, Output);
					bHasError = true;
				};

			bool bEvaluationSuccess = false;
			if (const FDataflowInput* InputToPull = SubGraphOutputNode.FindInput(CallerOutput.GetName()))
			{
				if (const FDataflowOutput* OutputToEvaluate = InputToPull->GetConnection())
				{
					// we need to make sure the graph output and caller output are of compatible type
					if (UE::Dataflow::AreTypesCompatible(OutputToEvaluate->GetType(), CallerOutput.GetType()))
					{
						const FDelegateHandle OnInfoHandle = OnContextHasInfo.AddLambda(OnInfo);
						const FDelegateHandle OnWarningHandle = OnContextHasWarning.AddLambda(OnWarning);
						const FDelegateHandle OnErrorHandle = OnContextHasError.AddLambda(OnError);

						if (Evaluate(*OutputToEvaluate))
						{
							// copy the cache value from this cachestore to the parent one 
							const TUniquePtr<FContextCacheElementBase>* CacheEntryToClone = GetDataImpl(OutputToEvaluate->CacheKey());
							if (CacheEntryToClone && CacheEntryToClone->IsValid())
							{
								TUniquePtr<FContextCacheElementBase> ClonedCacheEntry = (*CacheEntryToClone)->Clone(*this);
								ParentContext.SetDataImpl(CallerOutput.CacheKey(), MoveTemp(ClonedCacheEntry));
								bEvaluationSuccess = true;
							}
						}

						if (bHasError)
						{
							const FString ErrorMessage = TEXT("Subgraph call evaluation returned errors : see the details above");
							ParentContext.Error(ErrorMessage, &CallerNode, &CallerOutput);
						}
						if (bHasWarning)
						{
							const FString ErrorMessage = TEXT("Subgraph call evaluation returned warning errors : see the details above");
							ParentContext.Warning(ErrorMessage, &CallerNode, &CallerOutput);
						}

						OnContextHasInfo.Remove(OnInfoHandle);
						OnContextHasWarning.Remove(OnWarningHandle);
						OnContextHasError.Remove(OnErrorHandle);
					}
				}
			}
			return bEvaluationSuccess;
		}

		void EvaluateParentContext(const FDataflowOutput& SubGraphOutput)
		{
			SubGraphCallback.EvaluateParentContext(ParentContext, *this, SubGraphOutput);
		}

	private:
		FContext& ParentContext;
		const UE::Dataflow::ISubGraphContextCallback& SubGraphCallback;
	};

	FPropertyBagPropertyDesc GetPropertyBagPropertyDescFromDataflowConnection(const FDataflowConnection& Connection)
	{
		const FProperty* ConnectionProperty = Connection.GetProperty();
		check(ConnectionProperty);

		// AnyType require special treatment to make sure we give a concrete type
		if (Connection.IsAnyType())
		{
			EPropertyBagPropertyType PropertyType = EPropertyBagPropertyType::Count;

			if (Connection.IsType<bool>())
			{
				PropertyType = EPropertyBagPropertyType::Bool;
			}
			else if (Connection.IsType<int32>())
			{
				PropertyType = EPropertyBagPropertyType::Int32;
			}
			else if (Connection.IsType<int64>())
			{
				PropertyType = EPropertyBagPropertyType::Int64;
			}
			else if (Connection.IsType<uint32>())
			{
				PropertyType = EPropertyBagPropertyType::UInt32;
			}
			else if (Connection.IsType<uint64>())
			{
				PropertyType = EPropertyBagPropertyType::UInt64;
			}
			else if (Connection.IsType<float>())
			{
				PropertyType = EPropertyBagPropertyType::Float;
			}
			else if (Connection.IsType<double>())
			{
				PropertyType = EPropertyBagPropertyType::Double;
			}
			else if (Connection.IsType<FName>())
			{
				PropertyType = EPropertyBagPropertyType::Name;
			}
			else if (Connection.IsType<FString>())
			{
				PropertyType = EPropertyBagPropertyType::String;
			}
			else if (Connection.IsType<FText>())
			{
				PropertyType = EPropertyBagPropertyType::Text;
			}
			else
			{
				const FString TypeStr(Connection.GetType().ToString());
				if (TypeStr.StartsWith("U"))
				{
					// Nothing for now and use thefallback - may need fixing if we find there's an issue with that code path 
				}
				else if (TypeStr.StartsWith("F"))
				{
					static UPackage* CoreUObjectPkg = FindObjectChecked<UPackage>(nullptr, TEXT("/Script/CoreUObject"));
					const FName ShortTypeName(TypeStr.RightChop(1));
					UScriptStruct* Result = (UScriptStruct*)StaticFindObjectFastInternal(UScriptStruct::StaticClass(), CoreUObjectPkg, ShortTypeName, false, RF_NoFlags, EInternalObjectFlags::None);
					if (Result)
					{
						return FPropertyBagPropertyDesc(Connection.GetName(), EPropertyBagPropertyType::Struct, Result);
					}
				}
			}

			if (PropertyType != EPropertyBagPropertyType::Count)
			{
				return FPropertyBagPropertyDesc(Connection.GetName(), PropertyType);
			}
			else
			{
				// Fallback let's use the AnyType default (Value) type
				if (ConnectionProperty->GetClass()->IsChildOf(FStructProperty::StaticClass()))
				{
					if (const FStructProperty* StructProperty = CastField<FStructProperty>(ConnectionProperty))
					{
						if (const bool bInheritsFromAnyType = StructProperty->Struct->IsChildOf<FDataflowAnyType>())
						{
							for (TFieldIterator<FProperty> FieldIt(StructProperty->Struct); FieldIt; ++FieldIt)
							{
								FProperty* Prop = *FieldIt;
								if (Prop->GetFName() == "Value")
								{
									return FPropertyBagPropertyDesc(Connection.GetName(), Prop);
								}
							}
						}
					}
				}
			}
		}
		// default simply set property desc from the property
		return FPropertyBagPropertyDesc(Connection.GetName(), Connection.GetProperty());
	}

}

//////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Dataflow
{
	void RegisterSubGraphNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowSubGraphInputNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowSubGraphOutputNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowCallSubGraphNode);
	}
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowSubGraphInputNode::FDataflowSubGraphInputNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, DynamicConnections(UE::Dataflow::FPin::EDirection::OUTPUT, this, Cast<UDataflow>(InParam.OwningObject))
{
}

void FDataflowSubGraphInputNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Dataflow::SubGraphNodes::Private;

	if (FContextSubGraph* SubGraphContext = Context.AsType<FContextSubGraph>())
	{
		SubGraphContext->EvaluateParentContext(*Out);
	}
	else if (Out)
	{
		Out->SetNullValue(Context);
	}
}

void FDataflowSubGraphInputNode::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		// make sure the node is up to date with the serialized data
		DynamicConnections.Refresh();
	}
}

void FDataflowSubGraphInputNode::OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent)
{
	DynamicConnections.Refresh();
}

bool FDataflowSubGraphInputNode::SupportsDropConnectionOnNode(FName TypeName, UE::Dataflow::FPin::EDirection Direction) const
{ 
	return (Direction == UE::Dataflow::FPin::EDirection::INPUT);
}

const FDataflowConnection* FDataflowSubGraphInputNode::OnDropConnectionOnNode(const FDataflowConnection& DroppedConnection)
{
	using namespace  UE::Dataflow::SubGraphNodes;
	if (SupportsDropConnectionOnNode(DroppedConnection.GetType(), DroppedConnection.GetDirection()))
	{
		const FPropertyBagPropertyDesc Desc = Private::GetPropertyBagPropertyDescFromDataflowConnection(DroppedConnection);
		PropertyBag.AddProperties({ Desc });
		DynamicConnections.Refresh();
		return FindOutput(Desc.Name);
	}
	return nullptr;
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowSubGraphOutputNode::FDataflowSubGraphOutputNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, DynamicConnections(UE::Dataflow::FPin::EDirection::INPUT, this, Cast<UDataflow>(InParam.OwningObject))
{
}

void FDataflowSubGraphOutputNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	// nothing to do, the subgraph call node will be pull the inputs directly 
	// and this node has no outputs
}

void FDataflowSubGraphOutputNode::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		// make sure the node is up to date with the serialized data
		DynamicConnections.Refresh();
	}
}

void FDataflowSubGraphOutputNode::OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent)
{
	DynamicConnections.Refresh();
}

bool FDataflowSubGraphOutputNode::SupportsDropConnectionOnNode(FName TypeName, UE::Dataflow::FPin::EDirection Direction) const
{
	return (Direction == UE::Dataflow::FPin::EDirection::OUTPUT);
}


const FDataflowConnection* FDataflowSubGraphOutputNode::OnDropConnectionOnNode(const FDataflowConnection& DroppedConnection)
{
	using namespace  UE::Dataflow::SubGraphNodes;
	if (SupportsDropConnectionOnNode(DroppedConnection.GetType(), DroppedConnection.GetDirection()))
	{
		const FPropertyBagPropertyDesc Desc = Private::GetPropertyBagPropertyDescFromDataflowConnection(DroppedConnection);
		PropertyBag.AddProperties({ Desc });
		DynamicConnections.Refresh();
		return FindInput(Desc.Name);
	}
	return nullptr;
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowCallSubGraphNode::FDataflowCallSubGraphNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, DynamicInputs(UE::Dataflow::FPin::EDirection::INPUT, this, Cast<UDataflow>(InParam.OwningObject))
	, DynamicOutputs(UE::Dataflow::FPin::EDirection::OUTPUT, this, Cast<UDataflow>(InParam.OwningObject))
{
	DataflowAssetWeakPtr = Cast<UDataflow>(InParam.OwningObject);
}

FDataflowCallSubGraphNode::~FDataflowCallSubGraphNode()
{
	if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
	{
		UnregisterHandlers(DataflowAsset->FindSubGraphByGuid(SubGraphGuid));
	}
}

void FDataflowCallSubGraphNode::RegisterHandlers(UDataflowSubGraph* SubGraph)
{
	if (IsValid())
	{
		if (SubGraph)
		{
			OnGraphChangedHandle = SubGraph->AddOnGraphChangedHandler(FOnGraphChanged::FDelegate::CreateRaw(this, &FDataflowCallSubGraphNode::OnSubGraphChanged));
		}

		FDataflowSubGraphDelegates::OnSubGraphLoaded.AddRaw(this, &FDataflowCallSubGraphNode::OnSubGraphLoaded);
		FDataflowAssetDelegates::OnSubGraphsChanged.AddRaw(this, &FDataflowCallSubGraphNode::OnSomeSubGraphsChanged);
	}
}

void FDataflowCallSubGraphNode::UnregisterHandlers(UDataflowSubGraph* SubGraph)
{
	FDataflowAssetDelegates::OnSubGraphsChanged.RemoveAll(this);
	FDataflowSubGraphDelegates::OnSubGraphLoaded.RemoveAll(this);

	if (SubGraph)
	{
		SubGraph->RemoveOnGraphChangedHandler(OnGraphChangedHandle);
	}
}

void FDataflowCallSubGraphNode::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		SetSubGraphGuid(SubGraphGuid);
	}
}

void FDataflowCallSubGraphNode::SetSubGraphGuid(const FGuid& InSubGraphGuid)
{
	if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
	{
		UnregisterHandlers(DataflowAsset->FindSubGraphByGuid(SubGraphGuid));

		SubGraphGuid = InSubGraphGuid;

		RegisterHandlers(DataflowAsset->FindSubGraphByGuid(SubGraphGuid));

		SyncInputsPropertyBagWithSubGraph();
		SyncOutputsPropertyBagWithSubGraph();
	}
}

bool FDataflowCallSubGraphNode::IsValid() const
{
	return SubGraphGuid.IsValid();
}

void FDataflowCallSubGraphNode::OnSubGraphChanged(const struct FEdGraphEditAction& InAction)
{
	bool bInputsChanged = false;
	bool bOutputsChanged = false;

	for (const UEdGraphNode* EdNode : InAction.Nodes)
	{
		// Todo : use the template function in SubGraph code ? 
		if (const UDataflowEdNode* DataflowEdNode = Cast<const UDataflowEdNode>(EdNode))
		{
			if (TSharedPtr<const FDataflowNode> DataflowNode = DataflowEdNode->GetDataflowNode())
			{
				if (const FDataflowSubGraphInputNode* SubGraphInputNode = DataflowNode->AsType<FDataflowSubGraphInputNode>())
				{
					bInputsChanged = true;
				}
				else if (const FDataflowSubGraphOutputNode* SubGraphOutputNode = DataflowNode->AsType<FDataflowSubGraphOutputNode>())
				{
					bOutputsChanged = true;
				}
			}
		}
	}
	if (bInputsChanged)
	{
		SyncInputsPropertyBagWithSubGraph();
	}
	if (bOutputsChanged)
	{
		SyncOutputsPropertyBagWithSubGraph();
	}
}

void FDataflowCallSubGraphNode::OnSomeSubGraphsChanged(const UDataflow* InDataflowAsset, const FGuid& InSubGraphGuid, UE::Dataflow::ESubGraphChangedReason InReason)
{
	if (InSubGraphGuid == SubGraphGuid)
	{
		switch (InReason)
		{
		case UE::Dataflow::ESubGraphChangedReason::Created:
			// nothing to do, we should not have a newly created guid
			break;

		case UE::Dataflow::ESubGraphChangedReason::Renamed:
			// Todo(Dataflow) : we do not care about the name right now but we may if the name is displayed 
			break;

		case UE::Dataflow::ESubGraphChangedReason::Deleting:
			SetSubGraphGuid(FGuid());
			break;

		case UE::Dataflow::ESubGraphChangedReason::Deleted:
			break;
		}
	}
}

void FDataflowCallSubGraphNode::OnSubGraphLoaded(const UDataflowSubGraph& InSubGraph)
{
	if (InSubGraph.GetSubGraphGuid() == SubGraphGuid)
	{
		SetSubGraphGuid(SubGraphGuid);
	}
}

void FDataflowCallSubGraphNode::SyncInputsPropertyBagWithSubGraph()
{
	if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
	{
		if (UDataflowSubGraph* SubGraph = DataflowAsset->FindSubGraphByGuid(SubGraphGuid))
		{
			InputsPropertyBag.Reset();
			if (FDataflowSubGraphInputNode* SubGraphInputNode = SubGraph->GetInputNode())
			{
				InputsPropertyBag = SubGraphInputNode->GetPropertyBag(&DynamicInputs);
			}
		}
	}
	DynamicInputs.Refresh();
}

void FDataflowCallSubGraphNode::SyncOutputsPropertyBagWithSubGraph()
{
	if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
	{
		if (UDataflowSubGraph* SubGraph = DataflowAsset->FindSubGraphByGuid(SubGraphGuid))
		{
			OutputsPropertyBag.Reset();
			if (FDataflowSubGraphOutputNode* SubGraphOutputNode = SubGraph->GetOutputNode())
			{
				OutputsPropertyBag = SubGraphOutputNode->GetPropertyBag(&DynamicOutputs);
			}
		}
	}
	DynamicOutputs.Refresh();
}

const FInstancedPropertyBag& FDataflowCallSubGraphNode::GetPropertyBag(const FDataflowDynamicConnections* Caller)
{
	static FInstancedPropertyBag DefaultPropertyBag;
	if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
	{
		if (Caller == &DynamicInputs)
		{
			return InputsPropertyBag;
		}
		else if (Caller == &DynamicOutputs)
		{
			return OutputsPropertyBag;
		}
	}
	return DefaultPropertyBag;
}

void FDataflowCallSubGraphNode::EvaluateParentContext(UE::Dataflow::FContext& Context, UE::Dataflow::FContext& SubGraphContext, const FDataflowOutput& SubGraphOutput) const
{
	if (const FDataflowInput* Input = FindInput(SubGraphOutput.GetName()))
	{
		Input->PullValue(Context);
		if (const FDataflowOutput* Output = Input->GetConnection())
		{
			const TUniquePtr<UE::Dataflow::FContextCacheElementBase>* CacheEntryToClone = Context.GetDataImpl(Output->CacheKey());
			if (CacheEntryToClone && CacheEntryToClone->IsValid())
			{
				TUniquePtr<UE::Dataflow::FContextCacheElementBase> ClonedCacheEntry = (*CacheEntryToClone)->Clone(Context);
				SubGraphContext.SetDataImpl(SubGraphOutput.CacheKey(), MoveTemp(ClonedCacheEntry));
				return;
			}
		}
	}
	// default pass when everything else failed
	SubGraphOutput.SetNullValue(SubGraphContext);
}

void FDataflowCallSubGraphNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out)
	{
		if (TStrongObjectPtr<UDataflow> DataflowAsset = DataflowAssetWeakPtr.Pin())
		{
			if (UDataflowSubGraph* SubGraphToCall = DataflowAsset->FindSubGraphByGuid(SubGraphGuid))
			{
				if (const FDataflowSubGraphOutputNode* SubGraphOutputNode = SubGraphToCall->GetOutputNode())
				{
					// pulling the outputs and when the graph evaluate the remote left end of its graph OnInputValueRequested will be called
					UE::Dataflow::SubGraphNodes::Private::FContextSubGraph SubGraphContext(Context, *this);
					SubGraphContext.EvaluateSubGraph(*SubGraphOutputNode, *this, *Out);
				}
			}
		}
	}
}
