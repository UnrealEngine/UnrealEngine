// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementRoundedRectangle.h"

#include "DynamicMeshBuilder.h"
#include "FrameTypes.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"

namespace UE::Editor::InteractiveToolsFramework::Private
{
	namespace GizmoElementRoundedRectangleLocals
	{
		// Combined PDI DrawRectangleMesh and FRoundedRectangleMeshGenerator
		void DrawRoundedRectangleMesh(
			FPrimitiveDrawInterface* PDI,
			const FTransform& InTransform,
			const FVector& InUpDirection,
			const FVector& InSideDirection,
			float Width,
			float Height,
			const FVector4& CornerRadii, // X=TopLeft, Y=TopRight, Z=BottomRight, W=BottomLeft
			FMaterialRenderProxy* Material,
			const FColor& VertexColor,
			ESceneDepthPriorityGroup DepthPriority)
		{
			constexpr int32 NumRadiusVertices = 8;

			constexpr int32 NumWidthVertices = 2 + 2;
			constexpr int32 NumHeightVertices = 2 + 2;

			constexpr int32 NumCorners = 4;

			const FVector Normal = InUpDirection ^ InSideDirection;
 
			const FTransform LocalTransform = FTransform(InTransform.Rotator());

			const int32 NumVertices = NumWidthVertices * NumHeightVertices + NumCorners * (NumRadiusVertices - 1);
			const int32 NumTriangles = 2 * (NumWidthVertices - 1) * (NumHeightVertices - 1) + NumCorners * (NumRadiusVertices - 1);

			FDynamicMeshBuilder MeshBuilder(PDI->View->GetFeatureLevel());
			MeshBuilder.ReserveVertices(NumVertices);
			MeshBuilder.ReserveTriangles(NumTriangles);

			TArray<FDynamicMeshVertex> Vertices;
			Vertices.Reserve(NumVertices);

			TArray<uint32> VertexIndices;
			VertexIndices.Reserve(NumTriangles);

			auto MakeQuad = [&](const float InTop, const float InLeft, const float InWidth, const float InHeight)
			{
				auto MakeVertex = [&](const FVector3f::FReal X, const FVector3f::FReal Y) -> uint32
				{
					FVector Position = FVector(0.0f, X, Y);
					Position = LocalTransform.TransformPositionNoScale(Position);
					FDynamicMeshVertex Vertex;
					Vertex.Position = FVector3f(Position);
					Vertex.Color = VertexColor;
					Vertex.SetTangents(FVector3f::XAxisVector, FVector3f::YAxisVector, FVector3f::ZAxisVector);

					return static_cast<uint32>(Vertices.Emplace(Vertex));
				};

				uint32 TopLeftIndex = MakeVertex(InLeft, InTop);
				uint32 TopRightIndex = MakeVertex(InLeft + InWidth, InTop);
				uint32 BottomRightIndex = MakeVertex(InLeft + InWidth, InTop - InHeight);
				uint32 BottomLeftIndex = MakeVertex(InLeft, InTop - InHeight);

				VertexIndices.Append({ BottomRightIndex, TopRightIndex, TopLeftIndex });
				VertexIndices.Append({ BottomRightIndex, TopLeftIndex, BottomLeftIndex });

				VertexIndices.Append({ BottomRightIndex, TopLeftIndex, TopRightIndex });
				VertexIndices.Append({ BottomRightIndex, BottomLeftIndex, TopLeftIndex });
			};

			auto MakeCorner = [&](const FVector2f InCenter, const float InRadius, const float InFromAngle, const float InToAngle)
			{
				auto MakeVertex = [&](const FVector3f::FReal X, const FVector3f::FReal Y) -> uint32
				{
					FVector Position = FVector(0.0f, X, Y);
					Position = LocalTransform.TransformPositionNoScale(Position);

					FDynamicMeshVertex Vertex;
					Vertex.Position = FVector3f(Position);
					Vertex.Color = VertexColor;
					Vertex.SetTangents(FVector3f::XAxisVector, FVector3f::YAxisVector, FVector3f::ZAxisVector);
			
					return static_cast<uint32>(Vertices.Emplace(Vertex));
				};

				const uint32 CenterVertexIndex = MakeVertex(InCenter.X, InCenter.Y);

				auto MakeRadialVertex = [&](const FVector InDirection) -> uint32
				{
					FVector Position = FVector(0.0f, InCenter.X, InCenter.Y) + InDirection * InRadius;
					Position = LocalTransform.TransformPositionNoScale(Position);

					FDynamicMeshVertex Vertex(FVector3f(Position), FVector2f::ZeroVector, VertexColor);
					Vertex.SetTangents(FVector3f::XAxisVector, FVector3f::YAxisVector, FVector3f::ZAxisVector);
			
					return static_cast<uint32>(Vertices.Emplace(Vertex));
				};

				const double StartAngleRad = InFromAngle * UE_DOUBLE_TWO_PI;
				const double EndAngleRad = InToAngle * UE_DOUBLE_TWO_PI;

				const double StartAngleDeg = FMath::RadiansToDegrees(StartAngleRad);
				const double EndAngleDeg = FMath::RadiansToDegrees(EndAngleRad);

				auto y = StartAngleDeg + EndAngleDeg;
			
				for (int32 VertexIndex = 0; VertexIndex < NumRadiusVertices; ++VertexIndex)
				{
					const double Percent = VertexIndex / static_cast<double>(NumRadiusVertices - 1);
					const double Angle = FMath::Lerp(EndAngleRad, StartAngleRad, Percent);
					const double AngleDeg = FMath::RadiansToDegrees(Angle);

					const FVector VertexDirection = InUpDirection.RotateAngleAxis(AngleDeg, Normal).GetSafeNormal();

					MakeRadialVertex(VertexDirection);
				}

				for (uint32 VertexIndex = CenterVertexIndex + 1; VertexIndex < CenterVertexIndex + NumRadiusVertices; ++VertexIndex)
				{
					VertexIndices.Append({ CenterVertexIndex, VertexIndex, VertexIndex + 1 });
					VertexIndices.Append({ CenterVertexIndex, VertexIndex + 1, VertexIndex });
				}
			};

			const FVector3f::FReal HalfWidth = Width * 0.5f;
			const FVector3f::FReal HalfHeight = Height * 0.5f;

			const float Radius = static_cast<float>(CornerRadii.X);
			const float Radius2 = Radius * 2.0f;

			MakeCorner(FVector2f(-HalfWidth + Radius, HalfHeight - Radius), Radius, 0.75f, 1.0f);
			MakeQuad(HalfHeight, -HalfWidth + Radius, Width - Radius2, Height - Radius);
			MakeCorner(FVector2f(HalfWidth - Radius, HalfHeight - Radius), Radius, 0.0f, 0.25f);

			MakeQuad(HalfHeight - Radius, -HalfWidth, Radius, Height - Radius2);
			MakeQuad(HalfHeight - Radius, -HalfWidth + Radius, Width - Radius2, Height - Radius2);
			MakeQuad(HalfHeight - Radius, HalfWidth - Radius, Radius, Height - Radius2);

			MakeCorner(FVector2f(-HalfWidth + Radius, -HalfHeight + Radius), Radius, 0.5f, 0.75f);
			MakeQuad(-HalfHeight + Radius, -HalfWidth + Radius, Width - Radius2, Radius);
			MakeCorner(FVector2f(HalfWidth - Radius, -HalfHeight + Radius), Radius, 0.25f, 0.5f);

			MeshBuilder.AddVertices(Vertices);
			MeshBuilder.AddTriangles(VertexIndices);

			MeshBuilder.Draw(PDI, FTranslationMatrix(InTransform.GetLocation()), Material, static_cast<uint8>(DepthPriority));
		}
	}
}

void UGizmoElementRoundedRectangle::Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState)
{
	if (!ensure(RenderAPI))
	{
		return;
	}
	
	FRenderTraversalState CurrentRenderState(RenderState);
	bool bVisibleViewDependent = UpdateRenderState(RenderAPI, Center, CurrentRenderState);

	if (bVisibleViewDependent)
	{
		const FVector WorldUpAxis = CurrentRenderState.LocalToWorldTransform.TransformVectorNoScale(UpDirection);
		const FVector WorldSideAxis = CurrentRenderState.LocalToWorldTransform.TransformVectorNoScale(SideDirection);
		const FVector WorldCenter = CurrentRenderState.LocalToWorldTransform.TransformPosition(FVector::ZeroVector);
		const float WorldWidth = static_cast<float>(Width * CurrentRenderState.LocalToWorldTransform.GetScale3D().X);
		const float WorldHeight = static_cast<float>(Height * CurrentRenderState.LocalToWorldTransform.GetScale3D().X);
		const FVector4 WorldRadii = FVector4(TopLeftRadius, TopRightRadius, BottomRightRadius, BottomLeftRadius) * CurrentRenderState.LocalToWorldTransform.GetScale3D().X * 40.0;

		FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();

		if (bDrawMesh)
		{
			if (const UMaterialInterface* UseMaterial = CurrentRenderState.GetCurrentMaterial())
			{
				FColor VertexColor = CurrentRenderState.GetCurrentVertexColor().ToFColor(true);
				UE::Editor::InteractiveToolsFramework::Private::GizmoElementRoundedRectangleLocals::DrawRoundedRectangleMesh(
					PDI,
					CurrentRenderState.LocalToWorldTransform,
					UpDirection,
					SideDirection,
					WorldWidth,
					WorldHeight,
					WorldRadii,
					UseMaterial->GetRenderProxy(),
					VertexColor,
					SDPG_Foreground);
			}
		}

		if (bDrawLine)
		{
			const FSceneView* View = RenderAPI->GetSceneView();
			if (!ensure(View))
			{
				return;
			}

			float CurrentLineThickness = GetCurrentLineThickness(View->IsPerspectiveProjection(), View->FOV);

			// Boost depth bias for lines to avoid z-fighting with the fill (of this or other elements)
			const float LineDepthBias = 1.0f + CurrentLineThickness;

			FColor LineColor = CurrentRenderState.GetCurrentLineColor().ToFColor(true);
			DrawRectangle(PDI, WorldCenter, WorldUpAxis, WorldSideAxis, LineColor, WorldHeight, WorldWidth, SDPG_Foreground, 0.0f, LineDepthBias, bScreenSpaceLine);
		}
	}
}

FInputRayHit UGizmoElementRoundedRectangle::LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput)
{
	return Super::LineTrace(ViewContext, LineTraceState, RayOrigin, RayDirection, OutLineTraceOutput);
}

void UGizmoElementRoundedRectangle::SetUniformRadius(float InRadius)
{
	BottomLeftRadius = InRadius;
}

float UGizmoElementRoundedRectangle::GetTopLeftRadius() const
{
	return TopLeftRadius;
}

void UGizmoElementRoundedRectangle::SetTopLeftRadius(float InRadius)
{
	TopLeftRadius = InRadius;
}

float UGizmoElementRoundedRectangle::GetTopRightRadius() const
{
	return TopRightRadius;
}

void UGizmoElementRoundedRectangle::SetTopRightRadius(float InRadius)
{
	TopRightRadius = InRadius;
}

float UGizmoElementRoundedRectangle::GetBottomRightRadius() const
{
	return BottomRightRadius;
}

void UGizmoElementRoundedRectangle::SetBottomRightRadius(float InRadius)
{
	BottomRightRadius = InRadius;
}

float UGizmoElementRoundedRectangle::GetBottomLeftRadius() const
{
	return BottomLeftRadius;
}

void UGizmoElementRoundedRectangle::SetBottomLeftRadius(float InRadius)
{
	BottomLeftRadius = InRadius;
}
