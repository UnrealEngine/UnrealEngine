// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#define UE_API MESHMODELINGTOOLSEDITORONLY_API

namespace UE::Geometry
{
	class FDynamicMesh3;
	class FDynamicMeshOctree3;
}

namespace UE::MeshModelingToolsEditorOnly
{
	UE_API FText FormatPaintedValueAtFullPrecision(float Value);

	UE_API FText FormatPaintedValueWithDecimals(float Value, const FNumberFormattingOptions& Options);

	UE_API FText FormatPaintedValue(float Value, bool bAtFullPrecision, const FNumberFormattingOptions& Options);

	/** True if the vertex faces the eye and no triangle in the octree is between them. Eye position is in the mesh's local space. */
	UE_API bool IsVertexVisibleFromEye(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FDynamicMeshOctree3& Octree, const FVector3d& LocalEyePosition, int32 VertexID);
}

#undef UE_API
