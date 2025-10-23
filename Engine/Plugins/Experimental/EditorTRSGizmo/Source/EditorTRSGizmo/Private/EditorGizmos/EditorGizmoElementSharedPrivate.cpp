// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmoElementSharedPrivate.h"

#include "BaseGizmos/GizmoElementBox.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/TransformGizmoInterfaces.h"

namespace UE::Editor::InteractiveToolsFramework::Private
{
	FTransformGizmoScaleAdjuster::FTransformGizmoScaleAdjuster(
		const IToolsContextQueriesAPI* InQueriesAPI,
		const TWeakInterfacePtr<ITransformGizmoSource>& InTransformGizmoSource)
		: QueriesAPI(InQueriesAPI)
		, TransformGizmoSource(InTransformGizmoSource)
	{
		ensureAlways(InQueriesAPI);

		// @note: TransformGizmoSource isn't always expected to be valid
	}

	FTransform FTransformGizmoScaleAdjuster::GetAdjustedComponentToWorld(const GizmoRenderingUtil::ISceneViewInterface& InView, const FTransform& InCurrentComponentToWorld)
	{
		const float Scale = TransformGizmoSource.IsValid() ? TransformGizmoSource->GetGizmoScale() : 1.0f;
	
		auto GetCoordinateSystem = [&]()
		{
			if (TransformGizmoSource.IsValid())
			{
				return TransformGizmoSource->GetGizmoCoordSystemSpace(); 
			}

			return QueriesAPI ? QueriesAPI->GetCurrentCoordinateSystem() : EToolContextCoordinateSystem::World;
		};

		const bool bIsLocalCoordinateSpace = GetCoordinateSystem() == EToolContextCoordinateSystem::Local;

		// Construct only with the translation component
		FTransform AdjustedTransform(InCurrentComponentToWorld.GetTranslation());
		if (bIsLocalCoordinateSpace)
		{
			AdjustedTransform.SetRotation(InCurrentComponentToWorld.GetRotation());
		}

		AdjustedTransform.SetScale3D(FVector(Scale));

		return AdjustedTransform;
	}

	int32 GetAxisIndex(const EAxisList::Type InAxisList)
	{
		switch (InAxisList)
		{
		case EAxisList::X:
		case EAxisList::Left:
			return 0;

		case EAxisList::Y:
		case EAxisList::Up:
			return 1;

		case EAxisList::Z:
		case EAxisList::Forward:
			return 2;

		default:
			return INDEX_NONE;
		}
	}

	Geometry::FFrame3d MakeTransformedPlane(const FTransform& InTransform, const EToolContextCoordinateSystem InCoordinateSystem, const FVector& InForwardDirection, const FVector& InUpDirection, const FVector& InSideDirection)
	{
		const FVector PlaneOrigin = InTransform.GetLocation();

		FVector PlaneNormal = InForwardDirection;
		FVector PlaneAxisY = InUpDirection;
		FVector PlaneAxisZ = InSideDirection;

		const bool bIsLocal = InCoordinateSystem == EToolContextCoordinateSystem::Local;
		auto TransformAxis = [&](const FVector& InAxis)
		{
			if (bIsLocal)
			{
				return InTransform.TransformVectorNoScale(InAxis);	
			}

			return InAxis;
		};

		PlaneNormal = TransformAxis(PlaneNormal);
		PlaneAxisY = TransformAxis(PlaneAxisY);
		PlaneAxisZ = TransformAxis(PlaneAxisZ);

		const Geometry::FFrame3d Result = Geometry::FFrame3d(PlaneOrigin, PlaneNormal, PlaneAxisY, PlaneAxisZ);
		return Result;
	}

	Geometry::FFrame3d MakeTransformedPlaneForAxisList(
		const FTransform& InTransform,
		const UGizmoViewContext* InViewContext,
		const EToolContextCoordinateSystem InCoordinateSystem,
		const EAxisList::Type InAxisList,
		const TFunctionRef<const UGizmoElementBox*(const EAxisList::Type InAxisList)>& InGetPlanarElementFunc,
		const TFunctionRef<const UE::Editor::InteractiveToolsFramework::IPlaneProvider*(const EAxisList::Type InAxisList)>& InGetAxisPlaneProvider)
	{
		if (!InViewContext)
		{
			return Geometry::FFrame3d();
		}
	
		using namespace UE::Editor::InteractiveToolsFramework;

		const FVector PlaneOrigin = InTransform.GetLocation();

		FVector PlaneNormal = FVector::ForwardVector;
		FVector PlaneAxisY; // Up
		FVector PlaneAxisZ; // Side

		const bool bIsLocal = InCoordinateSystem == EToolContextCoordinateSystem::Local;
		auto TransformAxis = [&](const FVector& InAxis)
		{
			if (bIsLocal)
			{
				return InTransform.TransformVectorNoScale(InAxis);	
			}

			return InAxis;
		};

		if (IsAxisPlanar(InAxisList))
		{
			if (const UGizmoElementBox* PlanarElement = InGetPlanarElementFunc(InAxisList))
			{
				PlaneNormal = PlanarElement->GetViewDependentAxis();
				PlaneAxisY = PlanarElement->GetUpDirection();
				PlaneAxisZ = PlanarElement->GetSideDirection();

				PlaneNormal = TransformAxis(PlaneNormal);
				PlaneAxisY = TransformAxis(PlaneAxisY);
				PlaneAxisZ = TransformAxis(PlaneAxisZ);
			}
		}
		else if (IsAxisSingular(InAxisList))
		{
			if (const IPlaneProvider* AxisPlaneProvider = InGetAxisPlaneProvider(InAxisList))
			{
				return AxisPlaneProvider->MakePlane(InTransform, InViewContext, InCoordinateSystem, InAxisList);
			}
		}
		else
		{
			PlaneNormal = -InViewContext->GetViewDirection();
			PlaneAxisY = InViewContext->GetViewUp();
			PlaneAxisZ = InViewContext->GetViewRight();
		}

		return Geometry::FFrame3d(PlaneOrigin, PlaneNormal, PlaneAxisY, PlaneAxisZ);
	}

	Geometry::FFrame3d ModifyPlaneForView(
		const Geometry::FFrame3d& InPlane,
		const UGizmoViewContext* InViewContext,
		FVector& OutDirectionToRemove)
	{
		if (!InViewContext)
		{
			return Geometry::FFrame3d();
		}

		const FVector XAxis = InPlane.GetAxis(0);
		const FVector YAxis = InPlane.GetAxis(1);
		const FVector ZAxis = InPlane.GetAxis(2);

		const FVector ViewDirection = InViewContext->GetViewDirection();
		const FVector::FReal XDot = FMath::Abs(FVector::DotProduct(ViewDirection, XAxis));
		const FVector::FReal YDot = FMath::Abs(FVector::DotProduct(ViewDirection, YAxis));
		const FVector::FReal ZDot = FMath::Abs(FVector::DotProduct(ViewDirection, ZAxis));

		constexpr double DotThreshold = 0.1;

		FVector PrimaryDirection = InPlane.GetAxis(0); // X Axis is the plane normal
		if (FVector::DotProduct(PrimaryDirection, XAxis) > DotThreshold)
		{
			PrimaryDirection = (YDot > ZDot) ? YAxis : ZAxis;
			OutDirectionToRemove = (YDot > ZDot) ? ZAxis : YAxis;
		}
		else if (FVector::DotProduct(PrimaryDirection, YAxis) > DotThreshold)
		{
			PrimaryDirection = (XDot > ZDot) ? XAxis : ZAxis;
			OutDirectionToRemove = (XDot > ZDot) ? ZAxis : XAxis;
		}
		else
		{
			PrimaryDirection = (XDot > YDot) ? XAxis : YAxis;
			OutDirectionToRemove = (XDot > YDot) ? YAxis : XAxis;
		}

		Geometry::FFrame3d ModifiedPlane = InPlane;
		ModifiedPlane.AlignAxis(0, PrimaryDirection); // Align the plane normal to the primary direction

		return ModifiedPlane;
	}
}
