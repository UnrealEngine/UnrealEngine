// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PaintedValueDisplay.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshOctree3.h"

#define LOCTEXT_NAMESPACE "PaintedValueDisplay"

namespace UE::MeshModelingToolsEditorOnly
{
	FText FormatPaintedValueAtFullPrecision(float Value)
	{
		constexpr int32 MaxFractionalDigits = 18;
		int32 FractionalDigits = 0;
		double Scale = 1.0;
		while (FractionalDigits < MaxFractionalDigits
			&& (float)(FMath::RoundToDouble((double)Value * Scale) / Scale) != Value)
		{
			++FractionalDigits;
			Scale *= 10.0;
		}

		FNumberFormattingOptions Options;
		Options.SetUseGrouping(false).SetMinimumFractionalDigits(0).SetMaximumFractionalDigits(FractionalDigits);
		return FText::AsNumber(Value, &Options);
	}

	FText FormatPaintedValueWithDecimals(float Value, const FNumberFormattingOptions& Options)
	{
		const double Scale = FMath::Pow(10.0, (double)Options.MaximumFractionalDigits);
		const bool bRounded = (float)(FMath::RoundToDouble((double)Value * Scale) / Scale) != Value;
		const FText ValueText = FText::AsNumber(Value, &Options);
		if (bRounded)
		{
			return FText::Format(LOCTEXT("RoundedValueFormat", "{0}..."), ValueText);
		}
		return ValueText;
	}

	FText FormatPaintedValue(float Value, bool bAtFullPrecision, const FNumberFormattingOptions& Options)
	{
		return bAtFullPrecision ? FormatPaintedValueAtFullPrecision(Value) : FormatPaintedValueWithDecimals(Value, Options);
	}

	bool IsVertexVisibleFromEye(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FDynamicMeshOctree3& Octree, const FVector3d& LocalEyePosition, int32 VertexID)
	{
		using namespace UE::Geometry;

		FVertexInfo VertexInfo;
		Mesh.GetVertex(VertexID, VertexInfo, true, false, false);
		const FVector3d CameraToVertex = Normalized(VertexInfo.Position - LocalEyePosition);
		const FVector3d VertexNormal = FVector3d(VertexInfo.Normal);
		if (!VertexNormal.IsZero() && VertexNormal.Dot(CameraToVertex) > 0)
		{
			return false;
		}
		const double MaxDistance = (LocalEyePosition - VertexInfo.Position).Size() - UE_SMALL_NUMBER;
		const int32 HitTriangleID = Octree.FindNearestHitObject(FRay3d(LocalEyePosition, CameraToVertex), MaxDistance);
		if (HitTriangleID != IndexConstants::InvalidID && Mesh.IsTriangle(HitTriangleID))
		{
			return false;
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
