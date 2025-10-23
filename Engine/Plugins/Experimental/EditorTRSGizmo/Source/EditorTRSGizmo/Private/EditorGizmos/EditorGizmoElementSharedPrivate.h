// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/ViewBasedTransformAdjusters.h"
#include "FrameTypes.h"
#include "Math/Vector.h"
#include "Misc/AxisDisplayInfo.h"
#include "ToolContextInterfaces.h"
#include "UObject/WeakInterfacePtr.h"

class ITransformGizmoSource;
class UGizmoElementBox;
class UGizmoViewContext;

namespace UE::Editor::InteractiveToolsFramework
{
	class IPlaneProvider;
}

namespace UE::Editor::InteractiveToolsFramework::Private
{
	/** Adjuster to apply various scale adjustments provided by external sources. */
	class FTransformGizmoScaleAdjuster : public GizmoRenderingUtil::IViewBasedTransformAdjuster
	{
	public:
		explicit FTransformGizmoScaleAdjuster(const IToolsContextQueriesAPI* InQueriesAPI, const TWeakInterfacePtr<ITransformGizmoSource>& InTransformGizmoSource);

		virtual FTransform GetAdjustedComponentToWorld(const GizmoRenderingUtil::ISceneViewInterface& InView, const FTransform& InCurrentComponentToWorld) override;

	private:
		const IToolsContextQueriesAPI* QueriesAPI;
		TWeakInterfacePtr<ITransformGizmoSource> TransformGizmoSource;
	};

	template <EAxis::Type Axis>
	constexpr FVector GetAxisVector(const EAxisList::Type InAxisCoordinateSystem)
	{
		return FVector::ZeroVector;
	}

	template <>
	constexpr FVector GetAxisVector<EAxis::X>(const EAxisList::Type InAxisCoordinateSystem)
	{
		return FVector::XAxisVector;
	}

	template <>
	inline FVector GetAxisVector<EAxis::Y>(const EAxisList::Type InAxisCoordinateSystem)
	{
		return InAxisCoordinateSystem == EAxisList::LeftUpForward
			? -FVector::YAxisVector
			: FVector::YAxisVector;
	}

	template <>
	constexpr FVector GetAxisVector<EAxis::Z>(const EAxisList::Type InAxisCoordinateSystem)
	{
		return FVector::ZAxisVector;
	}

	template <EAxis::Type Axis>
	constexpr FVector GetAxisVector()
	{
		return GetAxisVector<Axis>(AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
	}

	inline FVector GetAxisVector(EAxis::Type InAxis)
	{
		switch (InAxis)
		{
		case EAxis::X:
			return GetAxisVector<EAxis::X>();

		case EAxis::Y:
			return GetAxisVector<EAxis::Y>();

		case EAxis::Z:
			return GetAxisVector<EAxis::Z>();

		case EAxis::None:
		default:
			return FVector::ZeroVector;
		}
	}
	
	inline bool IsAxisSingular(const EAxisList::Type InAxisList)
	{
		if (InAxisList == EAxisList::X || InAxisList == EAxisList::Y || InAxisList == EAxisList::Z)
		{
			return true;
		}

		if (InAxisList == EAxisList::Left || InAxisList == EAxisList::Forward || InAxisList == EAxisList::Up)
		{
			return true;
		}

		if (InAxisList == EAxisList::Screen)
		{
			return true;
		}

		return false;
	}
	
	inline bool IsAxisPlanar(const EAxisList::Type InAxisList)
	{
		if (InAxisList == EAxisList::XY || InAxisList == EAxisList::XZ || InAxisList == EAxisList::YZ)
		{
			return true;
		}

		if (InAxisList == EAxisList::LU || InAxisList == EAxisList::LF || InAxisList == EAxisList::UF)
		{
			return true;
		}

		return false;
	}

	inline EAxisList::Type GetPlaneNormalAxis(EAxisList::Type InPlaneAxis)
	{
		if (InPlaneAxis == EAxisList::YZ)
		{
			return EAxisList::X;
		}

		if (InPlaneAxis == EAxisList::XZ)
		{
			return EAxisList::Y;
		}

		if (InPlaneAxis == EAxisList::XY)
		{
			return EAxisList::Z;
		}

		if (InPlaneAxis == EAxisList::LU)
		{
			return EAxisList::Forward;
		}

		if (InPlaneAxis == EAxisList::UF)
		{
			return EAxisList::Left;
		}

		if (InPlaneAxis == EAxisList::LF)
		{
			return EAxisList::Up;
		}

		ensure(false);

		return EAxisList::None;
	}

	/** Get Forward, Up, Side vectors for the given axis. */
	template <typename RealType UE_REQUIRES(std::is_floating_point_v<RealType>)>
	void GetAxisBasis(EAxisList::Type InAxis, Math::TVector<RealType>& OutForward, Math::TVector<RealType>& OutUp, Math::TVector<RealType>& OutSide, const EAxisList::Type InAxisCoordinateSystem)
	{
		switch (InAxis)
		{
		case EAxisList::X:
		case EAxisList::Forward:
			OutForward = Math::TVector<RealType>::XAxisVector;
			OutUp = Math::TVector<RealType>::YAxisVector;
			OutSide = Math::TVector<RealType>::ZAxisVector;
			break;

		case EAxisList::Y:
		case EAxisList::Left:
			OutForward = Math::TVector<RealType>::YAxisVector;
			if (InAxisCoordinateSystem == EAxisList::LeftUpForward)
			{
				OutForward = -OutForward;
			}
			OutUp = Math::TVector<RealType>::ZAxisVector;
			OutSide = Math::TVector<RealType>::XAxisVector;	
			break;

		case EAxisList::Z:
		case EAxisList::Up:
			OutForward = Math::TVector<RealType>::ZAxisVector;
			OutUp = Math::TVector<RealType>::XAxisVector;
			OutSide = Math::TVector<RealType>::YAxisVector;
			break;

		// Screen, Uniform etc all use the same forward/up/side vectors
		case EAxisList::Screen:
		case EAxisList::All:
		case EAxisList::LeftUpForward:
			OutForward = Math::TVector<RealType>::XAxisVector;
			OutUp = Math::TVector<RealType>::YAxisVector;
			OutSide = Math::TVector<RealType>::ZAxisVector;
			break;

		default:
			break;
		}
	}

	/** Get Forward, Up, Side vectors for the given axis. */
	template <typename RealType UE_REQUIRES(std::is_floating_point_v<RealType>)>
	void GetAxisBasis(EAxisList::Type InAxis, Math::TVector<RealType>& OutForward, Math::TVector<RealType>& OutUp, Math::TVector<RealType>& OutSide)
	{
		return GetAxisBasis(InAxis, OutForward, OutUp, OutSide, AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
	}

	/** Returns an index (0-2) from the given AxisList. The AxisList should specify a single value. */
	int32 GetAxisIndex(const EAxisList::Type InAxisList);

	/** Utility to create a plane for the given transform and coordinate space. */
	Geometry::FFrame3d MakeTransformedPlane(
		const FTransform& InTransform,
		const EToolContextCoordinateSystem InCoordinateSystem,
		const FVector& InForwardDirection,
		const FVector& InUpDirection,
		const FVector& InSideDirection);

	/** Utility to create a plane for the given transform, coordinate space and axis list. */
	Geometry::FFrame3d MakeTransformedPlaneForAxisList(
		const FTransform& InTransform,
		const UGizmoViewContext* InViewContext,
		const EToolContextCoordinateSystem InCoordinateSystem,
		const EAxisList::Type InAxisList,
		const TFunctionRef<const UGizmoElementBox*(const EAxisList::Type InAxisList)>& InGetPlanarElementFunc,
		const TFunctionRef<const IPlaneProvider*(const EAxisList::Type InAxisList)>& InGetAxisPlaneProvider);

	/**
	 * Modifies the given plane so that it, as much as possible, faces the camera while remaining aligned with the original.
	 * OutDirectionToRemove can be used to constrain derived movement to a single axis.
	 */
	Geometry::FFrame3d ModifyPlaneForView(
		const Geometry::FFrame3d& InPlane,
		const UGizmoViewContext* InViewContext,
		FVector& OutDirectionToRemove);
}
