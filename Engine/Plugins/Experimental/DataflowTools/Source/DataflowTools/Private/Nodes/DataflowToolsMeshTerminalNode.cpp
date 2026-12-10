// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nodes/DataflowToolsMeshTerminalNode.h"

#include "Dataflow/DataflowMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowToolsMeshTerminalNode)

FDataflowToolsMeshTerminalNode::FDataflowToolsMeshTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
{
	RegisterInputConnection(&Mesh);
}

void FDataflowToolsMeshTerminalNode::Evaluate(UE::Dataflow::FContext& Context) const
{
}

UClass* FDataflowToolsMeshTerminalNode::GetAssetClass() const
{
	return UDataflowMesh::StaticClass();
}

void FDataflowToolsMeshTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	if (UDataflowMesh* const ResultMesh = Cast<UDataflowMesh>(Asset))
	{
		const UDataflowMesh* const InputMesh = GetValue(Context, &Mesh);
		if (InputMesh && InputMesh->GetDynamicMesh())
		{
			ResultMesh->SetDynamicMesh(InputMesh->GetDynamicMeshRef());
			ResultMesh->SetMaterials(InputMesh->GetMaterials());
		}
	}
}
