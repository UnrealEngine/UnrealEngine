// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowSimpleDebugDrawMesh.h"

int32 FSimpleDebugDrawMesh::GetMaxVertexIndex() const
{
	return Vertices.Num();
}

bool FSimpleDebugDrawMesh::IsValidVertex(int32 VertexIndex) const
{
	return VertexIndex > 0 && VertexIndex < Vertices.Num();
}

FVector FSimpleDebugDrawMesh::GetVertexPosition(int32 VertexIndex) const
{
	return Vertices[VertexIndex];
}

int32 FSimpleDebugDrawMesh::GetMaxTriangleIndex() const
{
	return Triangles.Num();
}

bool FSimpleDebugDrawMesh::IsValidTriangle(int32 TriangleIndex) const
{
	return TriangleIndex > 0 && TriangleIndex < Triangles.Num();
}

FIntVector3 FSimpleDebugDrawMesh::GetTriangle(int32 TriangleIndex) const
{
	return Triangles[TriangleIndex];
}

