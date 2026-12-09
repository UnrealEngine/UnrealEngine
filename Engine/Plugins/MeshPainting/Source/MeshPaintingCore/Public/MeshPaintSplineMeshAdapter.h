// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
