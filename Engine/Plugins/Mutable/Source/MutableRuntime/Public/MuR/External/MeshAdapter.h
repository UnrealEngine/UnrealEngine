// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Image.h"

#include "MeshAdapter.generated.h"

namespace UE::Mutable
{
	namespace Private
	{
		class FMesh;
		class CodeRunner;
	}


	USTRUCT()
	struct FMeshAdapter
	{
		GENERATED_BODY()
		
		friend Private::CodeRunner;

		FMeshAdapter();
		
		FMeshAdapter(const FMeshAdapter& Other);
		
		FMeshAdapter(FMeshAdapter&& Other) = delete;

		FMeshAdapter& operator=(const FMeshAdapter& Other);
		
		FMeshAdapter& operator=(FMeshAdapter&& Other) = delete;

		// Mesh interface
		MUTABLERUNTIME_API int32 GetNumVertices() const;

		MUTABLERUNTIME_API FVector3f GetVertex(int32 Index) const;

		MUTABLERUNTIME_API void SetVertex(int32 Index, const FVector3f& Vertex);
		
		MUTABLERUNTIME_API void RemoveVertices(const TBitArray<>& Vertices);
		
	private:
		Private::TManagedPtr<Private::FMesh> Mesh;
	};
}
