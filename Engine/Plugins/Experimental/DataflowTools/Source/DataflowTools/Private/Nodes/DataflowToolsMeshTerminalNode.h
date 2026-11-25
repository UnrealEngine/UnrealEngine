// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowTerminalNode.h"
#include "UObject/ObjectPtr.h"
#include "DataflowToolsMeshTerminalNode.generated.h"

class UDataflowMesh;

/** Output of a Dataflow tool template: its Mesh input replaces the mesh edited by UDataflowTemplateTool. */
USTRUCT(meta = (DataflowTerminal))
struct FDataflowToolsMeshTerminalNode : public FDataflowTerminalNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowToolsMeshTerminalNode, "DataflowToolsMeshTerminal", "Terminal", "Mesh Tool Template")

public:
	FDataflowToolsMeshTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	/** Does nothing: SetAssetValue pulls the mesh. */
	virtual void Evaluate(UE::Dataflow::FContext& Context) const override;

	/** Returns UDataflowMesh: the class SetAssetValue writes to. */
	virtual UClass* GetAssetClass() const override;

	/** Copies the Mesh input into Asset if it is a UDataflowMesh. */
	virtual void SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const override;

private:
	/** Mesh replacing the edited mesh. */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	TObjectPtr<const UDataflowMesh> Mesh;
};
