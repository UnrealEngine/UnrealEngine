// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowAttachment.h"
#include "PhysicsEngine/PhysicsAsset.h"

const FDataflowInstance& UDataflowAttachment::GetDataflowInstance() const
{
	return Instance;
}

FDataflowInstance& UDataflowAttachment::GetDataflowInstance()
{
	return Instance;
}

void UDataflowAttachment::PostLoad()
{
	Super::PostLoad();
	Instance.PostLoad();
}
