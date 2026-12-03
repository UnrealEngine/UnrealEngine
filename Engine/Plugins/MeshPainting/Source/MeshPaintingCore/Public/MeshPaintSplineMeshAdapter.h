// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshPaintStaticMeshAdapter.h"

#define UE_API MESHPAINTINGCORE_API

//////////////////////////////////////////////////////////////////////////
// FMeshPaintGeometryAdapterForSplineMeshes

class FMeshPaintSplineMeshComponentAdapter : public FMeshPaintStaticMeshComponentAdapter
{
public:
	UE_API virtual bool InitializeVertexData() override;
	/** Each spline mesh deforms the mesh its own way. */
	virtual bool IsGeometryPerComponent() const override { return true; }
};

//////////////////////////////////////////////////////////////////////////
// FMeshPaintGeometryAdapterForSplineMeshesFactory

class FMeshPaintSplineMeshComponentAdapterFactory : public FMeshPaintStaticMeshComponentAdapterFactory
{
public:
	UE_API virtual TSharedPtr<IMeshPaintComponentAdapter> Construct(class UMeshComponent* InComponent, int32 MeshLODIndex) const override;
};

#undef UE_API
