// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "BaseGizmos/GizmoElementCylinder.h"

#include "Algo/ForEach.h"
#include "BaseGizmos/GizmoMath.h"
#include "BaseGizmos/GizmoRenderingUtil.h"
#include "DynamicMeshBuilder.h"
#include "GizmoPrivateUtil.h"
#include "InputState.h"
#include "IO/IoDispatcher.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "SphereTypes.h"
#include "ToolDataVisualizer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GizmoElementCylinder)

namespace GizmoElementCylinderLocals
{
	constexpr int32 MaxNumDashes = 512; // Arbitrary maximum to prevent overflow in the case of very long cylinders

	/**
	 * Get the screen-space start and end for the given line (from origin, direction, length). Z is depth from view, XY are in pixel space.
	 * OutClampedWorldFraction is used when one or more of the end points is beyond the view bounds, and reflects the fraction of the line (in world space) that's visible,
	 * ie. if only 50% of the line is within the viewport, this will return 0.5. */
	void GetScreenSpaceLineStartEnd(const FSceneView* InSceneView, const FVector& InLineOrigin, const FVector& InLineDirection, const double& InLineLength, FVector& OutScreenStartPoint, FVector& OutScreenEndPoint, double& OutClampedWorldFraction)
	{
		const FIntRect ViewRect = InSceneView->UnscaledViewRect;

		FVector LineStart = InLineOrigin;
		FVector LineEnd = InLineOrigin + InLineDirection * InLineLength;

		FVector4 ScreenStartPoint = InSceneView->WorldToScreen(LineStart);
		FVector4 ScreenEndPoint = InSceneView->WorldToScreen(LineEnd);

		FVector2D UnclampedPixelStartPoint = FVector2D::ZeroVector;
		InSceneView->ScreenToPixel(ScreenStartPoint, UnclampedPixelStartPoint);

		FVector2D UnclampedPixelEndPoint = FVector2D::ZeroVector;
		InSceneView->ScreenToPixel(ScreenEndPoint, UnclampedPixelEndPoint);

		auto ClampToViewRect = [&](const FVector2D& InPoint)
		{
			// @see: FSceneView::CursorToScreen
			return FVector2D::Clamp(InPoint, FVector2D(ViewRect.Min.X, ViewRect.Min.Y), FVector2D(ViewRect.Max.X, ViewRect.Max.Y));
		};

		const FVector2D ClampedPixelStartPoint = ClampToViewRect(UnclampedPixelStartPoint);
		const FVector2D ClampedPixelEndPoint = ClampToViewRect(UnclampedPixelEndPoint);

		const double UnclampedLineLength = FVector2D::Distance(UnclampedPixelStartPoint, UnclampedPixelEndPoint);
		const double ClampedLineLength = FVector2D::Distance(ClampedPixelStartPoint, ClampedPixelEndPoint);

		const bool bIsClamped = !FMath::IsNearlyEqual(UnclampedLineLength, ClampedLineLength);

		// If clamped, we need to adjust the Z values to be at the clamped position along the line
		if (bIsClamped)
		{
			// @note: the frustum clipping code below could be cached, with start and end intersection world points which are then used if the corresponding point is out of bounds
			// @see: LevelEditorViewport.cpp TrimLineToFrustum
			FVector IntersectionPoint;
			for (const FPlane& FrustumPlane : InSceneView->ViewFrustum.Planes)
			{
				if (FMath::SegmentPlaneIntersection(LineStart, LineEnd, FrustumPlane, IntersectionPoint))
				{
					if ((FrustumPlane.Dot(IntersectionPoint - LineEnd) > UE_DOUBLE_SMALL_NUMBER))
					{
						LineStart = IntersectionPoint;
					}
					else
					{
						LineEnd = IntersectionPoint;
					}
				}
			}

			OutClampedWorldFraction = FVector::Distance(LineStart, LineEnd) / InLineLength;

			ScreenStartPoint = InSceneView->WorldToScreen(LineStart);
			ScreenEndPoint = InSceneView->WorldToScreen(LineEnd);
		}

		OutScreenStartPoint = FVector(ClampedPixelStartPoint.X, ClampedPixelStartPoint.Y, ScreenStartPoint.W);
		OutScreenEndPoint = FVector(ClampedPixelEndPoint.X, ClampedPixelEndPoint.Y, ScreenEndPoint.W);

		// Clip to near plane if needed
		OutScreenStartPoint.Z = FMath::Max(OutScreenStartPoint.Z, UE_DOUBLE_SMALL_NUMBER);
		OutScreenEndPoint.Z = FMath::Max(OutScreenEndPoint.Z, UE_DOUBLE_SMALL_NUMBER);
	}

	double GetPixelToWorldScaleAtScreenFraction(
		const double& InStartDepthInView, const double& InEndDepthInView,
		double InScreenFraction)
	{
		// Clamp screen fraction to normalized range
		InScreenFraction = FMath::Clamp(InScreenFraction, 0.0, 1.0);

		// Fraction from the end depth, scaled to the (start - end) range
		const double ScreenFractionFromEnd = FMath::Max(
        	(1.0 - InScreenFraction) * InEndDepthInView + (InScreenFraction * InStartDepthInView),
        	UE_DOUBLE_SMALL_NUMBER);

		// As a ratio, for parameterization square the result
		return InEndDepthInView / ScreenFractionFromEnd;
	}

	// Copy/Paste, with added Vertex Color, @see: PrimitiveDrawingUtil.h, DrawCylinder(...);
	void DrawCylinder(
		class FPrimitiveDrawInterface* PDI,
		const FMatrix& CylToWorld,
		const FVector& Base,
		const FVector& XAxis,
		const FVector& YAxis,
		const FVector& ZAxis,
		double Radius,
		double TopRadius,
		double HalfHeight,
		uint32 Sides,
		const FMaterialRenderProxy* MaterialInstance,
		uint8 DepthPriority,
		const FColor& InColor)
	{
		TArray<FDynamicMeshVertex> MeshVerts;
		TArray<uint32> MeshIndices;
		BuildTaperedCylinderVerts(Base, XAxis, YAxis, ZAxis, Radius, TopRadius, HalfHeight, Sides, MeshVerts, MeshIndices);

		Algo::ForEach(MeshVerts, [InColor](FDynamicMeshVertex& InVertex)
		{
			InVertex.Color = InColor;
		});

		FDynamicMeshBuilder MeshBuilder(PDI->View->GetFeatureLevel());
		MeshBuilder.AddVertices(MeshVerts);
		MeshBuilder.AddTriangles(MeshIndices);

		MeshBuilder.Draw(PDI, CylToWorld, MaterialInstance, DepthPriority);
	}
}

void UGizmoElementCylinder::Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState)
{
	FRenderTraversalState CurrentRenderState(RenderState);
	bool bVisibleViewDependent = UpdateRenderState(RenderAPI, Base, CurrentRenderState);

	if (bVisibleViewDependent)
	{
		if (const UMaterialInterface* UseMaterial = CurrentRenderState.GetCurrentMaterial())
		{
			// Line is too small to draw
			if (FMath::IsNearlyZero(Height))
			{
				return;
			}

			const FQuat Rotation = FRotationMatrix::MakeFromZ(Direction).ToQuat();
			const double HalfHeight = Height * 0.5;
			const FVector OriginOffset = Direction * HalfHeight;

			const FTransform RenderLocalToWorldTransform = FTransform(Rotation, OriginOffset) * CurrentRenderState.LocalToWorldTransform;
			const FMatrix RenderLocalToWorldMatrix = RenderLocalToWorldTransform.ToMatrixWithScale() * CurrentRenderState.SafeFlattenMatrix();
			FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();

			const FColor Color = CurrentRenderState.GetCurrentVertexColor().ToFColor(true);

			const FVector WorldOrigin = CurrentRenderState.LocalToWorldTransform.GetLocation();
			const FVector WorldDirection = CurrentRenderState.LocalToWorldTransform.TransformVectorNoScale(Direction);
			const double WorldHeight = Height * CurrentRenderState.LocalToWorldTransform.GetScale3D().X;
			
			// Get screen-space endpoints (used for visibility and for reparameterization, both world and screen-space)
            FVector ScreenStartPoint, ScreenEndPoint;
            double LineFractionInView = 1.0;
            GizmoElementCylinderLocals::GetScreenSpaceLineStartEnd(RenderAPI->GetSceneView(), WorldOrigin, WorldDirection, WorldHeight, ScreenStartPoint, ScreenEndPoint, LineFractionInView);

			const float HeightInView = Height * LineFractionInView;

			// Screen-space dashed: need to reparameterize screen fractions -> world fractions and scale radii per segment, only used in screen-space path
			const float ScreenSpaceHeight = FVector2D::Distance(FVector2D(ScreenStartPoint), FVector2D(ScreenEndPoint));

			auto AppendCylinder = [&](
				const double& InWorldStart, const double& InWorldEnd,
				const double& InRadiusScaleStart, const double& InRadiusScaleEnd,
				TArray<FDynamicMeshVertex>& OutVertices, TArray<uint32>& OutTriangleIndices)
			{
				const double WorldDashMid = 0.5 * (InWorldStart + InWorldEnd);
				const double HalfDashLength = 0.5 * (InWorldEnd - InWorldStart) * HeightInView;

				BuildTaperedCylinderVerts(
					(-FVector::UpVector * HalfHeight) + FVector::UpVector * (HeightInView * WorldDashMid),
					FVector::XAxisVector,
					FVector::YAxisVector,
					FVector::ZAxisVector,
					Radius * InRadiusScaleStart,
					Radius * InRadiusScaleEnd,
					HalfDashLength,
					NumSides,
					OutVertices,
					OutTriangleIndices);
			};

			/** Defines unique behavior for building dashes, which differs between world and screen-space. */
			struct FDashPolicy
			{
				/** Total length of the line. */
				double TotalLength = 0.0;

				/** Converts the given parameter along the length (0-1) to a world fraction. */
				TFunction<double(const double& InParam)> ParamToWorldFunction;

				/** Returns the radius scale at the given param (0-1) */
				TFunction<double(const double& InParam)> ParamToRadiusScaleFunction;
			};

			auto BuildDashes = [&](const FDashPolicy& InPolicy)
			{
				// Determine the number of dashes based on world or screen-space metrics
				const float DashAndGapLength = (DashLength + DashGapLength);
				const int32 NumDashes = FMath::Max(1, FMath::CeilToInt32(InPolicy.TotalLength / DashAndGapLength));
				const int32 AdjustedNumDashes = FMath::Min(GizmoElementCylinderLocals::MaxNumDashes, NumDashes);

				const bool bAddFillerDash = NumDashes - AdjustedNumDashes > 0;

				// Whether to add the filler dash before or after the dashes (used so that the closest geometry has dashes vs. the furthest.
				const bool bAddFillerBeforeDashes = bAddFillerDash && ScreenStartPoint.Z > ScreenEndPoint.Z;

				// Num Sides * 2 (top and bottom)
				const int32 NumVerticesPerDash = NumSides * 2;

				// Side Quads NumSides - 1 * 2 triangles per quad, Cap Tris (fan) = NumSides per cap
				const int32 NumTrianglesPerDash = ((NumSides - 1) * 2) + (NumSides * 2);

				const int32 NumCylinders = (AdjustedNumDashes + (bAddFillerDash ? 1 : 0));

				FDynamicMeshBuilder MeshBuilder(PDI->View->GetFeatureLevel());
				MeshBuilder.ReserveVertices(NumVerticesPerDash * NumCylinders);
				MeshBuilder.ReserveTriangles(NumTrianglesPerDash * NumCylinders);

				TArray<FDynamicMeshVertex> Vertices;
				Vertices.Reserve(NumVerticesPerDash * NumCylinders);

				TArray<uint32> TriangleIndices;
				TriangleIndices.Reserve(NumTrianglesPerDash * NumCylinders);

				auto AppendDash = [&](const double& InStart, const double& InEnd)
				{
					const double WorldStart = InPolicy.ParamToWorldFunction(InStart);
					const double WorldEnd = InPolicy.ParamToWorldFunction(InEnd);

					const double RadiusScaleStart = InPolicy.ParamToRadiusScaleFunction(InStart);
					const double RadiusScaleEnd = InPolicy.ParamToRadiusScaleFunction(InEnd);

					AppendCylinder(
						WorldStart,
						WorldEnd,
						RadiusScaleStart,
						RadiusScaleEnd,
						Vertices,
						TriangleIndices);
				};

				const int32 NumDashesForSpaceAllocation = FMath::Max(0, AdjustedNumDashes - 1 + (bAddFillerDash ? 1 : 0));
				const double SpaceForDashes = DashAndGapLength * NumDashesForSpaceAllocation;

				double UsedLength = 0.0;

				// Filler BEFORE dashes
				if (bAddFillerDash && bAddFillerBeforeDashes)
				{
					constexpr double FillerStart = 0.0;
					const double FillerEnd = (InPolicy.TotalLength - SpaceForDashes) / InPolicy.TotalLength;

					AppendDash(FillerStart, FillerEnd);

					UsedLength = InPolicy.TotalLength - SpaceForDashes;
				}
				
				int32 DashIndex = 0;
				while (UsedLength < InPolicy.TotalLength - 0.5 && DashIndex < AdjustedNumDashes)
				{
					// Clamp the dash length to avoid overshoot
					const double AdjustedDashLength = FMath::Min(DashLength, InPolicy.TotalLength - UsedLength);

					const double DashStart = UsedLength / InPolicy.TotalLength;
					const double DashEnd = (UsedLength + AdjustedDashLength) / InPolicy.TotalLength;

					AppendDash(DashStart, DashEnd);

					UsedLength += AdjustedDashLength + DashGapLength;
					++DashIndex;
				}

				// Filler AFTER dashes
				if (bAddFillerDash && !bAddFillerBeforeDashes)
				{
					const double RemainingLength = InPolicy.TotalLength - UsedLength;
					if (RemainingLength > UE_DOUBLE_SMALL_NUMBER)
					{
						const double FillerStart = UsedLength / InPolicy.TotalLength;
						constexpr double FillerEnd = 1.0;

						AppendDash(FillerStart, FillerEnd);
					}
				}

				// Colorize
				Algo::ForEach(
					Vertices,
					[Color](FDynamicMeshVertex& InVertex)
					{
						InVertex.Color = Color;
					});

				MeshBuilder.AddVertices(Vertices);
				MeshBuilder.AddTriangles(TriangleIndices);

				MeshBuilder.Draw(PDI, RenderLocalToWorldMatrix, UseMaterial->GetRenderProxy(), SDPG_Foreground);
			};

			if (bIsDashed)
			{
				if (bScreenSpace)
				{
					FDashPolicy ScreenSpaceDashPolicy;
					ScreenSpaceDashPolicy.TotalLength = ScreenSpaceHeight;
					ScreenSpaceDashPolicy.ParamToWorldFunction = [StartDepth = ScreenStartPoint.Z, EndDepth = ScreenEndPoint.Z](const double& InParam)
					{
						// Converts a screen-space fraction (0-1) to a world-space fraction (0-1), so that, for example,
						// the mid-point will appear to correctly to the viewer even if it's not the actual world-space mid-point.

						// Clamp screen fraction to normalized range
						const double ClampedParam = FMath::Clamp(InParam, 0.0, 1.0);

						return (ClampedParam * StartDepth) / (((1.0 - ClampedParam) * EndDepth) + (ClampedParam * StartDepth));
					};

					ScreenSpaceDashPolicy.ParamToRadiusScaleFunction = [StartDepth = ScreenStartPoint.Z, EndDepth = ScreenEndPoint.Z](const double& InParam)
					{
						return GizmoElementCylinderLocals::GetPixelToWorldScaleAtScreenFraction(StartDepth, EndDepth, InParam);
					};

					BuildDashes(ScreenSpaceDashPolicy);
				}
				else
				{
					FDashPolicy WorldSpaceDashPolicy;
					WorldSpaceDashPolicy.TotalLength = HeightInView;
					WorldSpaceDashPolicy.ParamToWorldFunction = [](const double& InParam) { return InParam; }; // Linear mapping in world-space
					WorldSpaceDashPolicy.ParamToRadiusScaleFunction = [](const double&) { return 1.0; }; // Constant radius in world-space

					BuildDashes(WorldSpaceDashPolicy);
				}
			}
			else // Solid, not dashed
			{
				if (bScreenSpace)
				{
					constexpr double Start = 0.0;
					constexpr double End = 1.0;

					const double RadiusScaleStart = GizmoElementCylinderLocals::GetPixelToWorldScaleAtScreenFraction(ScreenStartPoint.Z, ScreenEndPoint.Z, Start);
					const double RadiusScaleEnd = GizmoElementCylinderLocals::GetPixelToWorldScaleAtScreenFraction(ScreenStartPoint.Z, ScreenEndPoint.Z, End);

					GizmoElementCylinderLocals::DrawCylinder(
						PDI,
						RenderLocalToWorldMatrix,
						(-FVector::UpVector * HalfHeight) + FVector::UpVector * HalfHeight,
						FVector::XAxisVector,
						FVector::YAxisVector,
						FVector::ZAxisVector,
						Radius * RadiusScaleStart,
						Radius * RadiusScaleEnd,
						HalfHeight,
						NumSides,
						UseMaterial->GetRenderProxy(),
						SDPG_Foreground,
						Color);
				}
				else
				{
					GizmoElementCylinderLocals::DrawCylinder(
						PDI,
						RenderLocalToWorldMatrix,
						(-FVector::UpVector * HalfHeight) + FVector::UpVector * HalfHeight,
						FVector::XAxisVector,
						FVector::YAxisVector,
						FVector::ZAxisVector,
						Radius,
						Radius,
						HalfHeight,
						NumSides,
						UseMaterial->GetRenderProxy(),
						SDPG_Foreground,
						Color);
				}
			}
		}
	}
}

FInputRayHit UGizmoElementCylinder::LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput)
{
	FLineTraceTraversalState CurrentLineTraceState(LineTraceState);
	bool bHittableViewDependent = UpdateLineTraceState(ViewContext, Base, CurrentLineTraceState);

	if (bHittableViewDependent)
	{
		bool bIntersects = false;
		double RayParam = 0.0;
		
		double PixelHitThresholdAdjust = CurrentLineTraceState.PixelToWorldScale * PixelHitDistanceThreshold;
		double WorldHeight = Height * CurrentLineTraceState.LocalToWorldTransform.GetScale3D().X + PixelHitThresholdAdjust * 2.0;
		double WorldRadius = Radius * CurrentLineTraceState.LocalToWorldTransform.GetScale3D().X + PixelHitThresholdAdjust;
		const FVector WorldDirection = CurrentLineTraceState.LocalToWorldTransform.TransformVectorNoScale(Direction);
		const FVector LocalCenter = Direction * Height * 0.5;
		const FVector WorldCenter = CurrentLineTraceState.LocalToWorldTransform.TransformPosition(LocalCenter);

		// due to numerical imprecision, the ray origin needs to be clamped in ortho views
		// (cf. UEditorInteractiveToolsContext::GetRayFromMousePos)
		FVector ClampedRayOrigin(RayOrigin);
		const double DepthBias = UE::GizmoUtil::ClampRayOrigin(ViewContext, ClampedRayOrigin, RayDirection);
		
		GizmoMath::RayCylinderIntersection(
			WorldCenter,
			WorldDirection,
			WorldRadius,
			WorldHeight,
			ClampedRayOrigin, RayDirection,
			bIntersects, RayParam);

		if (bIntersects)
		{
			// add the depth bias if any
			RayParam += DepthBias;

			FInputRayHit RayHit = MakeRayHit(RayParam, OutLineTraceOutput);

			UE::Geometry::TRay<double> Ray(ClampedRayOrigin, RayDirection);
			FVector HitPoint = Ray.PointAt(RayParam);

			// We successfully hit, now check if we intersect the actual surface (rather than just within the PixelHitDistanceThreshold) ...
			// ... by negating the threshold
			WorldHeight -= PixelHitThresholdAdjust * 2.0;
			WorldRadius -= PixelHitThresholdAdjust;

			const double MinimumPixelHitThresholdAdjust = CurrentLineTraceState.PixelToWorldScale * MinimumPixelHitDistanceThreshold;
			WorldHeight += MinimumPixelHitThresholdAdjust * 2.0;
			WorldRadius += MinimumPixelHitThresholdAdjust;

			// Clamp both height and radius to a minimum of PixelToWorldScale to ensure hittability
			WorldHeight = FMath::Max(CurrentLineTraceState.PixelToWorldScale, WorldHeight);
			WorldRadius = FMath::Max(CurrentLineTraceState.PixelToWorldScale, WorldRadius);

			GizmoMath::RayCylinderIntersection(
				WorldCenter,
				WorldDirection,
				WorldRadius,
				WorldHeight,
				ClampedRayOrigin, RayDirection,
				bIntersects, RayParam);

			// We hit the surface
			if (bIntersects)
			{
				RayHit.HitDepth = RayParam + DepthBias;
				OutLineTraceOutput.bIsSurfaceHit = true;
			}

			return RayHit;
		}
	}

	return FInputRayHit();
}

void UGizmoElementCylinder::SetBase(const FVector& InBase)
{
	Base = InBase;
}

FVector UGizmoElementCylinder::GetBase() const
{
	return Base;
}

void UGizmoElementCylinder::SetDirection(const FVector& InDirection)
{
	Direction = InDirection;
	Direction.Normalize();
}

FVector UGizmoElementCylinder::GetDirection() const
{
	return Direction;
}

void UGizmoElementCylinder::SetHeight(float InHeight)
{
	Height = InHeight;
}

float UGizmoElementCylinder::GetHeight() const
{
	return Height;
}

void UGizmoElementCylinder::SetRadius(float InRadius)
{
	Radius = InRadius;
}

float UGizmoElementCylinder::GetRadius() const
{
	return Radius;
}

void UGizmoElementCylinder::SetNumSides(int32 InNumSides)
{
	NumSides = InNumSides;
}

int32 UGizmoElementCylinder::GetNumSides() const
{
	return NumSides;
}

void UGizmoElementCylinder::SetIsDashed(bool bInDashing)
{
	bIsDashed = bInDashing;
}

bool UGizmoElementCylinder::GetIsDashed() const
{
	return bIsDashed;
}

void UGizmoElementCylinder::SetDashParameters(const float InDashLength, const TOptional<float>& InGapLength)
{
	DashLength = InDashLength;
	DashGapLength = InGapLength.Get(InDashLength * 0.5f);
}

void UGizmoElementCylinder::GetDashParameters(float& OutDashLength, float& OutGapLength) const
{
	OutDashLength = DashLength;
	OutGapLength = DashGapLength;
}

void UGizmoElementCylinder::SetScreenSpace(bool bInScreenSpace)
{
	bScreenSpace = bInScreenSpace;
}

bool UGizmoElementCylinder::GetScreenSpace() const
{
	return bScreenSpace;
}
