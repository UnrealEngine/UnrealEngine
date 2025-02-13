// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowConnection.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "Dataflow/DataflowNode.h"
#include "StructUtils/PropertyBag.h"

#include "DataflowSubGraphNodes.generated.h"

struct FDataflowOutput;
struct FPropertyBagPropertyDesc;
class UDataflow;
class UDataflowSubGraph;

namespace UE::Dataflow
{
	enum class ESubGraphChangedReason: uint8;

	struct ISubGraphContextCallback
	{
		virtual void EvaluateParentContext(UE::Dataflow::FContext& Context, UE::Dataflow::FContext& SubGraphContext, const FDataflowOutput& SubGraphOutput) const = 0;
	};
}

USTRUCT()
struct FDataflowDynamicConnections
{
	GENERATED_USTRUCT_BODY()

	struct IOwnerInterface
	{
		virtual FDataflowNode* GetOwner(const FDataflowDynamicConnections* Caller) = 0;
		virtual const FInstancedPropertyBag& GetPropertyBag(const FDataflowDynamicConnections* Caller) = 0;
	};

public:
	FDataflowDynamicConnections();
	FDataflowDynamicConnections(UE::Dataflow::FPin::EDirection PInDirection, IOwnerInterface* OwnerInterface, UDataflow* DataflowAsset);

	void Refresh();

private:
	using FConnectionReference = UE::Dataflow::TConnectionReference<FDataflowAllTypes>;
	FConnectionReference GetConnectionReference(int32 Index) const;

	bool IsSupportedType(const FPropertyBagPropertyDesc& PropertyDesc);
	FDataflowConnection* CreateConnection(FConnectionReference Connectionreference);
	TArray<FDataflowConnection*> GetDynamicConnections() const;
	void ClearDynamicConnections();

	bool SetConnectionTypeFromPropertyDesc(FDataflowConnection& Connection, const FPropertyBagPropertyDesc& PropertyDesc);
	FName GetCppTypeFromPropertyDesc(const FPropertyBagPropertyDesc& PropertyDesc);
	FDataflowConnection* AddNewConnectionFromPropertyDesc(const FPropertyBagPropertyDesc& PropertyDesc);

private:
	UPROPERTY()
	TArray<FDataflowAllTypes> DynamicProperties;

	TMap<FName, FGuid> ConnectionNameToPropertyId;

	UE::Dataflow::FPin::EDirection PinDirection = UE::Dataflow::FPin::EDirection::NONE;
	IOwnerInterface* OwnerInterface;
	TWeakObjectPtr<UDataflow> DataflowAssetWeakPtr;
};

/**
* This node represent the inputs of a dataflow subgraph 
*/
USTRUCT(meta=(Icon="GraphEditor.Function_16x"))
struct FDataflowSubGraphInputNode
	: public FDataflowNode
	, public FDataflowDynamicConnections::IOwnerInterface
{
	GENERATED_USTRUCT_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowSubGraphInputNode, "SubGraphInput", "SubGraph", "")

public:
	FDataflowSubGraphInputNode(const UE::Dataflow::FNodeParameters& Param, FGuid InGuid = FGuid::NewGuid());

	/* Begin IOwnerInterface */
	virtual FDataflowNode* GetOwner(const FDataflowDynamicConnections* Caller) override { return this; }
	virtual const FInstancedPropertyBag& GetPropertyBag(const FDataflowDynamicConnections* Caller) override { return PropertyBag; }
	/* End IOwnerInterface */

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual void PostSerialize(const FArchive& Ar) override;
	virtual void OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent) override;

	virtual bool SupportsDropConnectionOnNode(FName TypeName, UE::Dataflow::FPin::EDirection Direction) const override;
	virtual const FDataflowConnection* OnDropConnectionOnNode(const FDataflowConnection& DroppedConnection) override;

	UPROPERTY()
	FDataflowDynamicConnections DynamicConnections;

	UPROPERTY(EditAnyWhere, Category = Inputs, Meta = (DisplayName = "Inputs"))
	FInstancedPropertyBag PropertyBag;
};


/**
* This node represent the Outputs of a dataflow subgraph
*/
USTRUCT(meta = (Icon = "GraphEditor.Function_16x"))
struct FDataflowSubGraphOutputNode 
	: public FDataflowNode
	, public FDataflowDynamicConnections::IOwnerInterface
{
	GENERATED_USTRUCT_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowSubGraphOutputNode, "SubGraphOutput", "SubGraph", "")

public:
	FDataflowSubGraphOutputNode(const UE::Dataflow::FNodeParameters& Param, FGuid InGuid = FGuid::NewGuid());

public:
	/* Begin IOwnerInterface */
	virtual FDataflowNode* GetOwner(const FDataflowDynamicConnections* Caller) override { return this; }
	virtual const FInstancedPropertyBag& GetPropertyBag(const FDataflowDynamicConnections* Caller) override { return PropertyBag; }
	/* End IOwnerInterface */

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual void PostSerialize(const FArchive& Ar) override;
	virtual void OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent) override;

	virtual bool SupportsDropConnectionOnNode(FName TypeName, UE::Dataflow::FPin::EDirection Direction) const override;
	virtual const FDataflowConnection* OnDropConnectionOnNode(const FDataflowConnection& DroppedConnection) override;

	// we want the user to be able to change the type of the properties in the property bag or rename them 
	virtual bool MakeConnectedPropertiesReadOnly() const override { return false; }

	UPROPERTY()
	FDataflowDynamicConnections DynamicConnections;

	UPROPERTY(EditAnyWhere, Category = Inputs, Meta = (DisplayName = "Inputs"))
	FInstancedPropertyBag PropertyBag;
};


USTRUCT(meta = (Icon = "GraphEditor.Function_16x"))
struct FDataflowCallSubGraphNode
	: public FDataflowNode
	, public FDataflowDynamicConnections::IOwnerInterface
	, public UE::Dataflow::ISubGraphContextCallback
{
	GENERATED_USTRUCT_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowCallSubGraphNode, "CallSubGraph", "SubGraph", "")

public:
	DATAFLOWENGINE_API FDataflowCallSubGraphNode(const UE::Dataflow::FNodeParameters& Param, FGuid InGuid = FGuid::NewGuid());
	DATAFLOWENGINE_API virtual ~FDataflowCallSubGraphNode() override;

	DATAFLOWENGINE_API void SetSubGraphGuid(const FGuid& Guid);
	DATAFLOWENGINE_API const FGuid& GetSubGraphGuid() const { return SubGraphGuid; }

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual void PostSerialize(const FArchive& Ar) override;

	/* Begin ISubGraphContextCallback */
	virtual void EvaluateParentContext(UE::Dataflow::FContext& Context, UE::Dataflow::FContext& SubGraphContext, const FDataflowOutput& SubGraphOutput) const override;
	/* End ISubGraphContextCallback */

	/* Begin IOwnerInterface */
	virtual FDataflowNode* GetOwner(const FDataflowDynamicConnections* Caller) override { return this; }
	virtual const FInstancedPropertyBag& GetPropertyBag(const FDataflowDynamicConnections* Caller) override;
	/* End IOwnerInterface */

	void UnregisterHandlers(UDataflowSubGraph* SubGraph);
	void RegisterHandlers(UDataflowSubGraph* SubGraph);
	void OnSubGraphChanged(const struct FEdGraphEditAction& InAction);
	void OnSomeSubGraphsChanged(const UDataflow* InDataflowAsset, const FGuid& InSubGraphGuid, UE::Dataflow::ESubGraphChangedReason InReason);
	void OnSubGraphLoaded(const UDataflowSubGraph& InSubGraph);
	
	void SyncInputsPropertyBagWithSubGraph();
	void SyncOutputsPropertyBagWithSubGraph();

	bool IsValid() const;

	UPROPERTY()
	FGuid SubGraphGuid;

	UPROPERTY()
	FDataflowDynamicConnections DynamicInputs;

	UPROPERTY()
	FInstancedPropertyBag InputsPropertyBag;

	UPROPERTY()
	FDataflowDynamicConnections DynamicOutputs;

	UPROPERTY()
	FInstancedPropertyBag OutputsPropertyBag;

	TWeakObjectPtr<UDataflow> DataflowAssetWeakPtr;
	FDelegateHandle OnGraphChangedHandle;
};

namespace UE::Dataflow
{
	void RegisterSubGraphNodes();
}
