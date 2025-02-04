// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowDebugDrawInterface.h"

struct FSimpleDebugDrawMesh : public IDataflowDebugDrawInterface::IDebugDrawMesh
{
	TArray<FVector> Vertices;
	TArray<FIntVector3> Triangles;

	DATAFLOWCORE_API virtual ~FSimpleDebugDrawMesh() = default;
	DATAFLOWCORE_API virtual int32 GetMaxVertexIndex() const override;
	DATAFLOWCORE_API virtual bool IsValidVertex(int32 VertexIndex) const override;
	DATAFLOWCORE_API virtual FVector GetVertexPosition(int32 VertexIndex) const override;

	DATAFLOWCORE_API virtual int32 GetMaxTriangleIndex() const override;
	DATAFLOWCORE_API virtual bool IsValidTriangle(int32 VertexIndex) const override;
	DATAFLOWCORE_API virtual FIntVector3 GetTriangle(int32 VertexIndex) const override;
};
