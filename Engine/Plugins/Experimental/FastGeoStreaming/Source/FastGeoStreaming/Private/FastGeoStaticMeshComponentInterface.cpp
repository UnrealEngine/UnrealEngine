// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoStaticMeshComponentInterface.h"
#include "FastGeoStaticMeshComponent.h"

UStaticMesh* FFastGeoStaticMeshComponentInterface::GetStaticMesh() const
{
	return FFastGeoStaticMeshComponentBase::GetStaticMeshComponent(this)->GetStaticMesh();
}

IPrimitiveComponent* FFastGeoStaticMeshComponentInterface::GetPrimitiveComponentInterface()
{
	return FFastGeoStaticMeshComponentBase::GetStaticMeshComponent(this)->GetPrimitiveComponentInterface();
}
