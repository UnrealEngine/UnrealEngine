// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeCurvesNode.h"

#include "Dataflow/DataflowMesh.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveProjection.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveSamplerNode.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Logging/LogMacros.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogDataflowStrokeCurves, Log, All);

namespace UE::Dataflow
{
	void RegisterStrokeCurveNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowStrokeCurvesNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowStrokeCurveSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_SETTINGS_BY_TYPE("FDataflowStrokeCurves", FLinearColor(0.2f, 0.8f, 1.f), 2.f);
	}
}

FDataflowStrokeCurvesNode::FDataflowStrokeCurvesNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowToolNode(InParam, InGuid)
{
	RegisterInputConnection(&Curves);
	RegisterInputConnection(&Surface);

	RegisterOutputConnection(&Curves, &Curves);
	RegisterOutputConnection(&Surface, &Surface);
}

namespace UE::Dataflow::StrokeCurves::Private
{
	const FName CurvesGroup("Curves");
	const FName PositionsAttribute("Positions");
	const FName NormalsAttribute("Normals");
	const FName PointWeightsAttribute("PointWeights");

	/** One per point, as int32 because a managed array collection has no array of bool. */
	const FName PointOnSurfaceAttribute("PointOnSurface");
	const FName ClosedAttribute("Closed");
	const FName WidthAttribute("Width");
	const FName CurveColorAttribute("Color");
	const FName CameraIndexAttribute("CameraIndex");

	const FName CamerasGroup("Cameras");
	const FName CameraOriginAttribute("Origin");
	const FName CameraDirectionAttribute("Direction");
	const FName CameraLookAtAttribute("LookAt");
	const FName CameraFieldOfViewAttribute("FieldOfView");
	const FName CameraViewTypeAttribute("ViewType");
	const FName CameraOrthoZoomAttribute("OrthoZoom");
	const FName CameraMirrorAxisAttribute("MirrorAxis");
	const FName CameraMirrorOffsetAttribute("MirrorOffset");

	/**
	* Every camera's world to clip transform, flattened row major into one group of scalars:
	* sixteen elements per camera, starting at the camera's index times NumProjectionElements.
	*
	* A managed array collection has no matrix type and no array of double, so the matrices cannot sit
	* on the camera elements themselves. The float types are no help either, since they would cost the
	* translation terms the precision they need away from the world origin.
	*/
	const FName ProjectionGroup("Projection");
	const FName ElementAttribute("Element");
	constexpr int32 NumProjectionElements = 16;

	void SaveCurvesToSnapshot(const FDataflowStrokeCurves& InCurves, FDataflowToolNodeSnapshot& OutSnapshot)
	{
		FManagedArrayCollection& Data = OutSnapshot.Data;
		Data.Reset();

		const int32 NumCurves = InCurves.Curves.Num();

		Data.AddGroup(CurvesGroup);
		Data.AddElements(NumCurves, CurvesGroup);

		TManagedArray<TArray<FVector3f>>& Positions = Data.AddAttribute<TArray<FVector3f>>(PositionsAttribute, CurvesGroup);
		TManagedArray<TArray<FVector3f>>& Normals = Data.AddAttribute<TArray<FVector3f>>(NormalsAttribute, CurvesGroup);
		TManagedArray<TArray<float>>& PointWeights = Data.AddAttribute<TArray<float>>(PointWeightsAttribute, CurvesGroup);
		TManagedArray<TArray<int32>>& PointOnSurface = Data.AddAttribute<TArray<int32>>(PointOnSurfaceAttribute, CurvesGroup);
		TManagedArray<bool>& Closed = Data.AddAttribute<bool>(ClosedAttribute, CurvesGroup);
		TManagedArray<float>& Width = Data.AddAttribute<float>(WidthAttribute, CurvesGroup);
		TManagedArray<FLinearColor>& Color = Data.AddAttribute<FLinearColor>(CurveColorAttribute, CurvesGroup);
		TManagedArray<int32>& CameraIndex = Data.AddAttribute<int32>(CameraIndexAttribute, CurvesGroup);

		int32 NumPoints = 0;
		for (int32 CurveIndex = 0; CurveIndex < NumCurves; ++CurveIndex)
		{
			const FDataflowStrokeCurve& Curve = InCurves.Curves[CurveIndex];

			TArray<FVector3f>& CurvePositions = Positions[CurveIndex];
			TArray<FVector3f>& CurveNormals = Normals[CurveIndex];
			TArray<float>& CurveWeights = PointWeights[CurveIndex];
			TArray<int32>& CurveOnSurface = PointOnSurface[CurveIndex];
			CurvePositions.Reserve(Curve.Points.Num());
			CurveNormals.Reserve(Curve.Points.Num());
			CurveWeights.Reserve(Curve.Points.Num());
			CurveOnSurface.Reserve(Curve.Points.Num());

			for (const FDataflowStrokeCurvePoint& Point : Curve.Points)
			{
				CurvePositions.Add(Point.Position);
				CurveNormals.Add(Point.Normal);
				CurveWeights.Add(Point.Weight);
				CurveOnSurface.Add(Point.bOnSurface ? 1 : 0);
			}

			Closed[CurveIndex] = Curve.bClosed;
			Width[CurveIndex] = Curve.Width;
			Color[CurveIndex] = Curve.Color;
			CameraIndex[CurveIndex] = Curve.CameraIndex;

			NumPoints += Curve.Points.Num();
		}

		const int32 NumCameras = InCurves.Cameras.Num();

		Data.AddGroup(CamerasGroup);
		Data.AddElements(NumCameras, CamerasGroup);

		TManagedArray<FVector3d>& Origin = Data.AddAttribute<FVector3d>(CameraOriginAttribute, CamerasGroup);
		TManagedArray<FVector3d>& Direction = Data.AddAttribute<FVector3d>(CameraDirectionAttribute, CamerasGroup);
		TManagedArray<FVector3d>& LookAt = Data.AddAttribute<FVector3d>(CameraLookAtAttribute, CamerasGroup);
		TManagedArray<float>& FieldOfView = Data.AddAttribute<float>(CameraFieldOfViewAttribute, CamerasGroup);
		TManagedArray<int32>& ViewType = Data.AddAttribute<int32>(CameraViewTypeAttribute, CamerasGroup);
		TManagedArray<float>& OrthoZoom = Data.AddAttribute<float>(CameraOrthoZoomAttribute, CamerasGroup);
		TManagedArray<int32>& MirrorAxis = Data.AddAttribute<int32>(CameraMirrorAxisAttribute, CamerasGroup);
		TManagedArray<float>& MirrorOffset = Data.AddAttribute<float>(CameraMirrorOffsetAttribute, CamerasGroup);

		Data.AddGroup(ProjectionGroup);
		Data.AddElements(NumCameras * NumProjectionElements, ProjectionGroup);
		TManagedArray<double>& Projection = Data.AddAttribute<double>(ElementAttribute, ProjectionGroup);

		for (int32 CameraIdx = 0; CameraIdx < NumCameras; ++CameraIdx)
		{
			const FDataflowStrokeCamera& Camera = InCurves.Cameras[CameraIdx];

			Origin[CameraIdx] = Camera.Origin;
			Direction[CameraIdx] = Camera.Direction;
			LookAt[CameraIdx] = Camera.LookAt;
			FieldOfView[CameraIdx] = Camera.FOVDegrees;
			ViewType[CameraIdx] = int32(Camera.ViewType);
			OrthoZoom[CameraIdx] = Camera.OrthoZoom;
			MirrorAxis[CameraIdx] = int32(Camera.MirrorAxis.GetValue());
			MirrorOffset[CameraIdx] = Camera.MirrorOffset;

			const int32 ProjectionBase = CameraIdx * NumProjectionElements;
			for (int32 Row = 0; Row < 4; ++Row)
			{
				for (int32 Column = 0; Column < 4; ++Column)
				{
					Projection[ProjectionBase + Row * 4 + Column] = Camera.ViewProjection.M[Row][Column];
				}
			}
		}

		OutSnapshot.Name = TEXT("Stroke Curves");
		OutSnapshot.Description = FString::Format(TEXT("{0} curves, {1} points, {2} cameras"),
			{ FString::FormatAsNumber(NumCurves), FString::FormatAsNumber(NumPoints), FString::FormatAsNumber(NumCameras) });
	}

	void LoadCurvesFromSnapshot(const FDataflowToolNodeSnapshot& InSnapshot, FDataflowStrokeCurves& OutCurves)
	{
		const FManagedArrayCollection& Data = InSnapshot.Data;

		OutCurves.Curves.Reset();
		OutCurves.Cameras.Reset();

		const TManagedArray<TArray<FVector3f>>* const Positions = Data.FindAttribute<TArray<FVector3f>>(PositionsAttribute, CurvesGroup);
		const TManagedArray<TArray<FVector3f>>* const Normals = Data.FindAttribute<TArray<FVector3f>>(NormalsAttribute, CurvesGroup);
		const TManagedArray<TArray<float>>* const PointWeights = Data.FindAttribute<TArray<float>>(PointWeightsAttribute, CurvesGroup);
		const TManagedArray<TArray<int32>>* const PointOnSurface = Data.FindAttribute<TArray<int32>>(PointOnSurfaceAttribute, CurvesGroup);
		const TManagedArray<bool>* const Closed = Data.FindAttribute<bool>(ClosedAttribute, CurvesGroup);
		const TManagedArray<float>* const Width = Data.FindAttribute<float>(WidthAttribute, CurvesGroup);
		const TManagedArray<FLinearColor>* const Color = Data.FindAttribute<FLinearColor>(CurveColorAttribute, CurvesGroup);
		const TManagedArray<int32>* const CameraIndex = Data.FindAttribute<int32>(CameraIndexAttribute, CurvesGroup);

		if (!Positions && Data.NumElements(CurvesGroup) > 0)
		{
			UE_LOGF(LogDataflowStrokeCurves, Warning,
				"A stroke curves snapshot holds %d curves with no positions, so the drawing cannot be read back. It was most likely written by a build whose schema has since changed.",
				Data.NumElements(CurvesGroup));
		}

		// Only the positions are worth refusing a curve over, since without them there is no curve.
		// Everything else falls back, so an attribute this schema has not always had, or has since
		// renamed, costs a curve its colour rather than costing the artist the whole drawing.
		if (Positions)
		{
			const int32 NumCurves = Data.NumElements(CurvesGroup);
			OutCurves.Curves.Reserve(NumCurves);

			for (int32 CurveIndex = 0; CurveIndex < NumCurves; ++CurveIndex)
			{
				const TArray<FVector3f>& CurvePositions = (*Positions)[CurveIndex];

				const TArray<FVector3f>* const CurveNormals = Normals ? &(*Normals)[CurveIndex] : nullptr;
				const TArray<float>* const CurveWeights = PointWeights ? &(*PointWeights)[CurveIndex] : nullptr;
				const TArray<int32>* const CurveOnSurface = PointOnSurface ? &(*PointOnSurface)[CurveIndex] : nullptr;

				FDataflowStrokeCurve& Curve = OutCurves.Curves.AddDefaulted_GetRef();
				Curve.bClosed = Closed && (*Closed)[CurveIndex];
				Curve.Width = Width ? (*Width)[CurveIndex] : FDataflowStrokeCurve::DefaultWidth;
				Curve.Color = Color ? (*Color)[CurveIndex] : FLinearColor::White;
				Curve.CameraIndex = CameraIndex ? (*CameraIndex)[CurveIndex] : INDEX_NONE;

				Curve.Points.Reserve(CurvePositions.Num());
				for (int32 PointIndex = 0; PointIndex < CurvePositions.Num(); ++PointIndex)
				{
					FDataflowStrokeCurvePoint& Point = Curve.Points.AddDefaulted_GetRef();
					Point.Position = CurvePositions[PointIndex];
					Point.Normal = CurveNormals && CurveNormals->IsValidIndex(PointIndex)
						? (*CurveNormals)[PointIndex] : FVector3f::UpVector;
					Point.Weight = CurveWeights && CurveWeights->IsValidIndex(PointIndex)
						? (*CurveWeights)[PointIndex] : 1.0f;

					// A snapshot written before the flag existed holds nothing but cast points.
					Point.bOnSurface = !CurveOnSurface || !CurveOnSurface->IsValidIndex(PointIndex)
						|| (*CurveOnSurface)[PointIndex] != 0;
				}
			}
		}

		const TManagedArray<FVector3d>* const Origin = Data.FindAttribute<FVector3d>(CameraOriginAttribute, CamerasGroup);
		const TManagedArray<FVector3d>* const Direction = Data.FindAttribute<FVector3d>(CameraDirectionAttribute, CamerasGroup);
		const TManagedArray<float>* const FieldOfView = Data.FindAttribute<float>(CameraFieldOfViewAttribute, CamerasGroup);
		const TManagedArray<FVector3d>* const LookAt = Data.FindAttribute<FVector3d>(CameraLookAtAttribute, CamerasGroup);
		const TManagedArray<int32>* const ViewType = Data.FindAttribute<int32>(CameraViewTypeAttribute, CamerasGroup);
		const TManagedArray<float>* const OrthoZoom = Data.FindAttribute<float>(CameraOrthoZoomAttribute, CamerasGroup);
		const TManagedArray<int32>* const MirrorAxis = Data.FindAttribute<int32>(CameraMirrorAxisAttribute, CamerasGroup);
		const TManagedArray<float>* const MirrorOffset = Data.FindAttribute<float>(CameraMirrorOffsetAttribute, CamerasGroup);
		const TManagedArray<double>* const Projection = Data.FindAttribute<double>(ElementAttribute, ProjectionGroup);

		if (Origin && Direction && FieldOfView)
		{
			const int32 NumCameras = Data.NumElements(CamerasGroup);
			OutCurves.Cameras.Reserve(NumCameras);

			const bool bHasProjections = Projection
				&& Data.NumElements(ProjectionGroup) == NumCameras * NumProjectionElements;

			for (int32 CameraIdx = 0; CameraIdx < NumCameras; ++CameraIdx)
			{
				FDataflowStrokeCamera& Camera = OutCurves.Cameras.AddDefaulted_GetRef();
				Camera.Origin = (*Origin)[CameraIdx];
				Camera.Direction = (*Direction)[CameraIdx];
				Camera.FOVDegrees = (*FieldOfView)[CameraIdx];

				// Guarded on their own, so a snapshot written before the view type was recorded still
				// loads its cameras and just falls back to a perspective one.
				if (LookAt)
				{
					Camera.LookAt = (*LookAt)[CameraIdx];
				}
				if (ViewType)
				{
					Camera.ViewType = EDataflowStrokeViewType((*ViewType)[CameraIdx]);
				}
				if (OrthoZoom)
				{
					Camera.OrthoZoom = (*OrthoZoom)[CameraIdx];
				}

				// make sure an axis out of range reads as a camera that was not mirrored
				if (MirrorAxis && MirrorOffset)
				{
					const int32 Axis = (*MirrorAxis)[CameraIdx];
					Camera.MirrorAxis = (Axis >= int32(EAxis::X) && Axis <= int32(EAxis::Z)) ? EAxis::Type(Axis) : EAxis::None;
					Camera.MirrorOffset = (*MirrorOffset)[CameraIdx];
				}

				if (bHasProjections)
				{
					const int32 ProjectionBase = CameraIdx * NumProjectionElements;
					for (int32 Row = 0; Row < 4; ++Row)
					{
						for (int32 Column = 0; Column < 4; ++Column)
						{
							Camera.ViewProjection.M[Row][Column] = (*Projection)[ProjectionBase + Row * 4 + Column];
						}
					}
				}
			}
		}
	}
}

void FDataflowStrokeCurvesNode::SaveCurves(UE::Dataflow::FContext& Context, const FDataflowStrokeCurves& InCurves)
{
	FDataflowStrokeCurves CurvesToSave = InCurves;
	CurvesToSave.Sanitize();

	FDataflowToolNodeSnapshot& Snapshot = AddSnapshot(Context);
	UE::Dataflow::StrokeCurves::Private::SaveCurvesToSnapshot(CurvesToSave, Snapshot);

	// Adding the snapshot invalidates while it is still empty, so the drawing needs one of its own.
	Invalidate();
}

bool FDataflowStrokeCurvesNode::LoadCurves(const UE::Dataflow::FContext& Context, FDataflowStrokeCurves& OutCurves) const
{
	const FDataflowToolNodeSnapshot* const Snapshot = GetActiveSnapshot(Context);
	if (!Snapshot)
	{
		return false;
	}

	UE::Dataflow::StrokeCurves::Private::LoadCurvesFromSnapshot(*Snapshot, OutCurves);

	return true;
}

const UDataflowMesh* FDataflowStrokeCurvesNode::GetSurface(UE::Dataflow::FContext& Context) const
{
	return GetValue(Context, &Surface).Get();
}

void FDataflowStrokeCurvesNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Curves))
	{
		FDataflowStrokeCurves OutCurves = GetValue(Context, &Curves);

		FDataflowStrokeCurves OwnCurves;
		const bool bHasOwnCurves = LoadCurves(Context, OwnCurves) && !OwnCurves.Curves.IsEmpty();

		OutCurves.Append(MoveTemp(OwnCurves));

		if (OutCurves.Curves.IsEmpty())
		{
			SetValue(Context, MoveTemp(OutCurves), &Curves);

			return;
		}

		const UDataflowMesh* const SurfaceMesh = GetValue(Context, &Surface);
		const UE::Geometry::FDynamicMesh3* const Mesh = SurfaceMesh ? SurfaceMesh->GetDynamicMesh() : nullptr;

		if (Mesh)
		{
			// Rebuilt per evaluation rather than cached: the node only re-evaluates when an input
			// changed, and a changed surface is exactly when the tree would have to be thrown away.
			const UE::Geometry::FDynamicMeshAABBTree3 SurfaceTree(Mesh);

			// Everything on the way out, not just this node's own drawing. A chain can carry curves
			// past a node that reshaped the surface, and leaving those where an earlier node put
			// them would hand the sampler a drawing that no longer sits on the mesh beside it.
			UE::Dataflow::StrokeCurves::ReprojectCurves(SurfaceTree,
				Settings.SearchRadius, Settings.NormalThreshold, OutCurves);
			OutCurves.Sanitize();
		}
		else if (bHasOwnCurves)
		{
			// The stored curves still go downstream, so the drawing is visibly stale rather than gone.
			Context.Error(TEXT("No surface reached this StrokeCurves node, so its curves cannot follow an edit made upstream. Connect a mesh to the Surface input."), this, Out);
		}

		SetValue(Context, MoveTemp(OutCurves), &Curves);
	}
	else if (Out->IsA(&Surface))
	{
		SafeForwardInput(Context, &Surface, &Surface);
	}
}
