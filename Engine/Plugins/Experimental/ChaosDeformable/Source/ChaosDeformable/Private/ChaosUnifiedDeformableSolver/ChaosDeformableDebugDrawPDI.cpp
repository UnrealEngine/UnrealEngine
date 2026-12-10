// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDrawPDI.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "Engine/EngineTypes.h"
#include "PrimitiveDrawingUtils.h"
#if WITH_EDITOR
#include "CanvasItem.h"
#include "DynamicMeshBuilder.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Materials/Material.h"
#include "SceneView.h"
#endif

namespace Chaos
{
#if WITH_EDITOR
	namespace Private
	{
		static const UMaterial* GetShadedDebugDrawMaterial()
		{
			static TObjectPtr<const UMaterial> ShadedMaterial = LoadObject<UMaterial>(nullptr, TEXT("/Engine/EditorMaterials/Cloth/CameraLitVertexColor.CameraLitVertexColor"), nullptr, LOAD_None, nullptr);
			return ShadedMaterial;
		}
	}
#endif

	FDeformableDebugDrawPDI::FDeformableDebugDrawPDI(FPrimitiveDrawInterface* InPDI, FCanvas* InCanvas, const FSceneView* InSceneView)
		: PDI(InPDI)
		, Canvas(InCanvas)
		, SceneView(InSceneView)
	{
	}

	// ---- State management ----

	void FDeformableDebugDrawPDI::SetColor(const FLinearColor& InColor)
	{
		CurrentColor = InColor;
	}

	void FDeformableDebugDrawPDI::SetPointSize(float Size)
	{
		CurrentPointSize = Size;
	}

	void FDeformableDebugDrawPDI::SetLineWidth(double Width)
	{
		CurrentLineWidth = Width;
	}

	// Intentionally empty -- wireframe/shaded/translucent mode is determined by which code path the caller takes, not by state flags.
	void FDeformableDebugDrawPDI::SetWireframe(bool /*bInWireframe*/) {}
	void FDeformableDebugDrawPDI::SetShaded(bool /*bInShaded*/) {}
	void FDeformableDebugDrawPDI::SetTranslucent(bool /*bInShadedTranslucent*/) {}

	void FDeformableDebugDrawPDI::SetForegroundPriority()
	{
		CurrentDepthPriority = SDPG_MAX;
	}

	void FDeformableDebugDrawPDI::SetWorldPriority()
	{
		CurrentDepthPriority = SDPG_World;
	}

	void FDeformableDebugDrawPDI::ResetAllState()
	{
		CurrentColor = FLinearColor::White;
		CurrentPointSize = 1.f;
		CurrentLineWidth = 1.0;
		CurrentDepthPriority = SDPG_MAX;
	}

	// ---- Draw methods ----

	void FDeformableDebugDrawPDI::DrawPoint(const FVector& Position) const
	{
#if WITH_EDITOR
		if (PDI)
		{
			PDI->DrawPoint(Position, CurrentColor, CurrentPointSize, CurrentDepthPriority);
		}
#endif
	}

	void FDeformableDebugDrawPDI::DrawLine(const FVector& Start, const FVector& End) const
	{
#if WITH_EDITOR
		if (PDI)
		{
			PDI->DrawLine(Start, End, CurrentColor, CurrentDepthPriority, 0.0f, 0.001f);
		}
#endif
	}

	void FDeformableDebugDrawPDI::DrawText3d(const FString& String, const FVector& Location) const
	{
#if WITH_EDITOR
		if (Canvas && SceneView)
		{
			FVector2D PixelLocation;
			if (SceneView->WorldToPixel(Location, PixelLocation))
			{
				const float DPIScale = Canvas->GetDPIScale();
				FCanvasTextItem TextItem(PixelLocation / DPIScale, FText::FromString(String), GEngine->GetSmallFont(), CurrentColor);
				TextItem.Scale = FVector2D::UnitVector;
				TextItem.EnableShadow(FLinearColor::Black);
				TextItem.Draw(Canvas);
			}
		}
#endif
	}

	void FDeformableDebugDrawPDI::DrawBox(const FVector& Extents, const FQuat& Rotation, const FVector& Center, double UniformScale) const
	{
		const FVector ScaledExtents = Extents * UniformScale;
		const FVector Corners[8] =
		{
			Center + Rotation.RotateVector(FVector(-ScaledExtents.X, -ScaledExtents.Y, -ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector( ScaledExtents.X, -ScaledExtents.Y, -ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector( ScaledExtents.X,  ScaledExtents.Y, -ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector(-ScaledExtents.X,  ScaledExtents.Y, -ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector(-ScaledExtents.X, -ScaledExtents.Y,  ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector( ScaledExtents.X, -ScaledExtents.Y,  ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector( ScaledExtents.X,  ScaledExtents.Y,  ScaledExtents.Z)),
			Center + Rotation.RotateVector(FVector(-ScaledExtents.X,  ScaledExtents.Y,  ScaledExtents.Z)),
		};
		// Bottom face
		DrawLine(Corners[0], Corners[1]); DrawLine(Corners[1], Corners[2]);
		DrawLine(Corners[2], Corners[3]); DrawLine(Corners[3], Corners[0]);
		// Top face
		DrawLine(Corners[4], Corners[5]); DrawLine(Corners[5], Corners[6]);
		DrawLine(Corners[6], Corners[7]); DrawLine(Corners[7], Corners[4]);
		// Vertical edges
		DrawLine(Corners[0], Corners[4]); DrawLine(Corners[1], Corners[5]);
		DrawLine(Corners[2], Corners[6]); DrawLine(Corners[3], Corners[7]);
	}

	void FDeformableDebugDrawPDI::DrawSphere(const FVector& Center, double Radius) const
	{
		Chaos::FConstDebugDrawHandle Handle(*this);
		DeformableDebugDraw::DrawWireSphere(Handle, Center, Radius);
	}

	void FDeformableDebugDrawPDI::DrawCapsule(const FVector& Center, const double& Radius, const double& HalfHeight, const FVector& XAxis, const FVector& YAxis, const FVector& ZAxis) const
	{
		// Draw two half-sphere caps and connecting lines
		constexpr int32 NumSegments = 12;
		const FVector TopCenter = Center + ZAxis * HalfHeight;
		const FVector BottomCenter = Center - ZAxis * HalfHeight;

		const double AngleStep = 2.0 * UE_PI / NumSegments;

		// Full circles around the caps (in XY plane of the capsule)
		for (int32 i = 0; i < NumSegments; ++i)
		{
			const double Angle0 = i * AngleStep;
			const double Angle1 = (i + 1) * AngleStep;
			const FVector Dir0 = XAxis * FMath::Cos(Angle0) + YAxis * FMath::Sin(Angle0);
			const FVector Dir1 = XAxis * FMath::Cos(Angle1) + YAxis * FMath::Sin(Angle1);
			DrawLine(TopCenter + Dir0 * Radius, TopCenter + Dir1 * Radius);
			DrawLine(BottomCenter + Dir0 * Radius, BottomCenter + Dir1 * Radius);
		}

		// Half-circle arcs for top cap (XZ and YZ planes)
		const double HalfAngleStep = UE_PI / NumSegments;
		for (int32 i = 0; i < NumSegments; ++i)
		{
			const double Angle0 = i * HalfAngleStep;
			const double Angle1 = (i + 1) * HalfAngleStep;
			// XZ arc (top)
			const FVector T0 = TopCenter + (XAxis * FMath::Sin(Angle0) + ZAxis * FMath::Cos(Angle0)) * Radius;
			const FVector T1 = TopCenter + (XAxis * FMath::Sin(Angle1) + ZAxis * FMath::Cos(Angle1)) * Radius;
			DrawLine(T0, T1);
			// YZ arc (top)
			const FVector T2 = TopCenter + (YAxis * FMath::Sin(Angle0) + ZAxis * FMath::Cos(Angle0)) * Radius;
			const FVector T3 = TopCenter + (YAxis * FMath::Sin(Angle1) + ZAxis * FMath::Cos(Angle1)) * Radius;
			DrawLine(T2, T3);
			// XZ arc (bottom, mirrored)
			const FVector B0 = BottomCenter + (XAxis * FMath::Sin(Angle0) - ZAxis * FMath::Cos(Angle0)) * Radius;
			const FVector B1 = BottomCenter + (XAxis * FMath::Sin(Angle1) - ZAxis * FMath::Cos(Angle1)) * Radius;
			DrawLine(B0, B1);
			// YZ arc (bottom, mirrored)
			const FVector B2 = BottomCenter + (YAxis * FMath::Sin(Angle0) - ZAxis * FMath::Cos(Angle0)) * Radius;
			const FVector B3 = BottomCenter + (YAxis * FMath::Sin(Angle1) - ZAxis * FMath::Cos(Angle1)) * Radius;
			DrawLine(B2, B3);
		}

		// 4 connecting lines
		DrawLine(TopCenter + XAxis * Radius, BottomCenter + XAxis * Radius);
		DrawLine(TopCenter - XAxis * Radius, BottomCenter - XAxis * Radius);
		DrawLine(TopCenter + YAxis * Radius, BottomCenter + YAxis * Radius);
		DrawLine(TopCenter - YAxis * Radius, BottomCenter - YAxis * Radius);
	}

	void FDeformableDebugDrawPDI::DrawMesh(const IDebugDrawMesh& Mesh) const
	{
#if WITH_EDITOR
		if (!PDI || !PDI->View)
		{
			return;
		}

		const UMaterial* Material = Private::GetShadedDebugDrawMaterial();
		if (!Material)
		{
			return;
		}

		FDynamicMeshBuilder MeshBuilder(PDI->View->GetFeatureLevel());

		const bool bMeshHasVertexColor = Mesh.HasVertexColor();
		const FColor FallbackColor = CurrentColor.ToFColor(true);
		for (int32 VertexIndex = 0; VertexIndex < Mesh.GetMaxVertexIndex(); ++VertexIndex)
		{
			if (!Mesh.IsValidVertex(VertexIndex))
			{
				continue;
			}
			const FVector3f Position(Mesh.GetVertexPosition(VertexIndex));
			const FVector3f Normal(Mesh.GetVertexNormal(VertexIndex));
			const FVector3f Tangent = FVector3f::CrossProduct(Normal, FVector3f::UpVector).GetSafeNormal();
			const FColor FinalColor = bMeshHasVertexColor ? Mesh.GetVertexColor(VertexIndex) : FallbackColor;
			MeshBuilder.AddVertex(FDynamicMeshVertex(Position, Tangent, Normal, FVector2f(0.f, 0.f), FinalColor));
		}

		for (int32 TriangleIndex = 0; TriangleIndex < Mesh.GetMaxTriangleIndex(); ++TriangleIndex)
		{
			if (!Mesh.IsValidTriangle(TriangleIndex))
			{
				continue;
			}
			const FIntVector3 Tri = Mesh.GetTriangle(TriangleIndex);
			MeshBuilder.AddTriangle(Tri.X, Tri.Y, Tri.Z);
		}

		// Draw the shaded debug mesh in the foreground so it sits on top of the coincident render mesh instead of z-fighting it.
		MeshBuilder.Draw(PDI, FMatrix::Identity, Material->GetRenderProxy(), SDPG_Foreground, false, false);
#endif
	}

} // namespace Chaos
#endif // CHAOS_DEBUG_DRAW
