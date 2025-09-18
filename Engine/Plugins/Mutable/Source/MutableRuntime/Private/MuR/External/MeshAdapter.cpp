// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/MeshAdapter.h"

#include "MuR/Mesh.h"
#include "MuR/MeshPrivate.h"


namespace UE::Mutable
{
	using namespace Private;


	FMeshAdapter::FMeshAdapter()
	{
		Mesh = MakeShared<FMesh>();
	}
	

	FMeshAdapter::FMeshAdapter(const FMeshAdapter& Other)
	{
		Mesh->CopyFrom(*Other.Mesh);
	}

	
	FMeshAdapter& FMeshAdapter::operator=(const FMeshAdapter& Other)
	{
		Mesh->CopyFrom(*Other.Mesh);
		return *this;
	}


	int32 FMeshAdapter::GetNumVertices() const
	{
		return Mesh->GetVertexCount();
	}

	FVector3f FMeshAdapter::GetVertex(int32 Index) const
	{
		MeshBufferIterator<EMeshBufferFormat::Float32, float, 3> BasePositionIter(Mesh->VertexBuffers, EMeshBufferSemantic::Position, 0);
		BasePositionIter += Index;

		return BasePositionIter.GetAsVec3f();
	}

	
	void FMeshAdapter::SetVertex(int32 Index, const FVector3f& Vertex)
	{
		MeshBufferIterator<EMeshBufferFormat::Float32, float, 3> BasePositionIter(Mesh->VertexBuffers, EMeshBufferSemantic::Position, 0);
		BasePositionIter += Index;

		BasePositionIter.SetFromVec3f(Vertex);
	}
}
